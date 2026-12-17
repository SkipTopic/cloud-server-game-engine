#include "cse_json.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct CseJsonString {
    char *data;
    size_t length;
} CseJsonString;

typedef struct CseJsonArray {
    CseJson **items;
    size_t count;
    size_t capacity;
} CseJsonArray;

typedef struct CseJsonObject {
    char **keys;
    CseJson **values;
    size_t count;
    size_t capacity;
} CseJsonObject;

struct CseJson {
    CseJsonType type;
    union {
        bool boolean;
        double number;
        CseJsonString string;
        CseJsonArray array;
        CseJsonObject object;
    } as;
};

typedef struct Parser {
    const char *start;
    const char *text;
    size_t length;
    size_t pos;
    int depth;
    char *err;
    size_t errCap;
    bool failed;
} Parser;

static void parser_error(Parser *p, const char *message)
{
    if (p->failed) return;
    p->failed = true;
    size_t line = 1, col = 1;
    for (size_t i = 0; i < p->pos && i < p->length; i++) {
        if (p->text[i] == '\n') {
            line++;
            col = 1;
        } else {
            col++;
        }
    }
    cse_set_error(p->err, p->errCap, "JSON line %zu, column %zu: %s", line, col, message);
}

static void parser_skip_ws(Parser *p)
{
    while (p->pos < p->length) {
        const unsigned char c = (unsigned char)p->text[p->pos];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') p->pos++;
        else break;
    }
}

static CseJson *json_new(Parser *p, CseJsonType type)
{
    CseJson *v = (CseJson *)calloc(1, sizeof(CseJson));
    if (v == NULL) {
        parser_error(p, "out of memory");
        return NULL;
    }
    v->type = type;
    return v;
}

static bool buffer_append(char **buf, size_t *length, size_t *capacity, const char *data, size_t n)
{
    if (*length + n + 1 > *capacity) {
        size_t next = (*capacity == 0) ? 64 : *capacity * 2;
        while (next < *length + n + 1) next *= 2;
        char *grown = (char *)realloc(*buf, next);
        if (grown == NULL) return false;
        *buf = grown;
        *capacity = next;
    }
    memcpy(*buf + *length, data, n);
    *length += n;
    (*buf)[*length] = '\0';
    return true;
}

static bool buffer_char(char **buf, size_t *length, size_t *capacity, char c)
{
    return buffer_append(buf, length, capacity, &c, 1);
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool parse_hex4(Parser *p, uint32_t *value)
{
    if (p->pos + 4 > p->length) {
        parser_error(p, "truncated unicode escape");
        return false;
    }
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        const int d = hex_digit(p->text[p->pos + i]);
        if (d < 0) {
            parser_error(p, "invalid unicode escape");
            return false;
        }
        v = (v << 4) | (uint32_t)d;
    }
    p->pos += 4;
    *value = v;
    return true;
}

static bool parse_string_raw(Parser *p, CseJsonString *out)
{
    if (p->pos >= p->length || p->text[p->pos] != '"') {
        parser_error(p, "expected string");
        return false;
    }
    p->pos++;
    char *buf = NULL;
    size_t length = 0, capacity = 0;
    while (p->pos < p->length) {
        const unsigned char c = (unsigned char)p->text[p->pos++];
        if (c == '"') {
            if (buf == NULL) {
                buf = (char *)malloc(1);
                if (buf == NULL) {
                    parser_error(p, "out of memory");
                    return false;
                }
                buf[0] = '\0';
            }
            out->data = buf;
            out->length = length;
            return true;
        }
        if (c < 0x20) {
            parser_error(p, "unescaped control character in string");
            free(buf);
            return false;
        }
        if (c != '\\') {
            if (!buffer_char(&buf, &length, &capacity, (char)c)) {
                parser_error(p, "out of memory");
                free(buf);
                return false;
            }
            continue;
        }
        if (p->pos >= p->length) {
            parser_error(p, "truncated escape sequence");
            free(buf);
            return false;
        }
        const char esc = p->text[p->pos++];
        char outChar = '\0';
        bool useChar = true;
        switch (esc) {
            case '"': outChar = '"'; break;
            case '\\': outChar = '\\'; break;
            case '/': outChar = '/'; break;
            case 'b': outChar = '\b'; break;
            case 'f': outChar = '\f'; break;
            case 'n': outChar = '\n'; break;
            case 'r': outChar = '\r'; break;
            case 't': outChar = '\t'; break;
            case 'u': {
                useChar = false;
                uint32_t cp = 0;
                if (!parse_hex4(p, &cp)) {
                    free(buf);
                    return false;
                }
                if (cp >= 0xD800 && cp <= 0xDBFF) {
                    if (p->pos + 2 > p->length || p->text[p->pos] != '\\' || p->text[p->pos + 1] != 'u') {
                        parser_error(p, "high surrogate without low surrogate");
                        free(buf);
                        return false;
                    }
                    p->pos += 2;
                    uint32_t low = 0;
                    if (!parse_hex4(p, &low)) {
                        free(buf);
                        return false;
                    }
                    if (low < 0xDC00 || low > 0xDFFF) {
                        parser_error(p, "invalid low surrogate");
                        free(buf);
                        return false;
                    }
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                    parser_error(p, "unexpected low surrogate");
                    free(buf);
                    return false;
                }
                char encoded[5];
                const int count = cse_utf8_encode(cp, encoded);
                if (count == 0 || !buffer_append(&buf, &length, &capacity, encoded, (size_t)count)) {
                    parser_error(p, "out of memory");
                    free(buf);
                    return false;
                }
                break;
            }
            default:
                parser_error(p, "invalid escape sequence");
                free(buf);
                return false;
        }
        if (useChar && !buffer_char(&buf, &length, &capacity, outChar)) {
            parser_error(p, "out of memory");
            free(buf);
            return false;
        }
    }
    parser_error(p, "unterminated string");
    free(buf);
    return false;
}

static bool parse_value(Parser *p, CseJson **out);

static CseJson *parse_array(Parser *p)
{
    CseJson *arr = json_new(p, CSE_JSON_ARRAY);
    if (arr == NULL) return NULL;
    p->pos++; // [
    parser_skip_ws(p);
    if (p->pos < p->length && p->text[p->pos] == ']') {
        p->pos++;
        return arr;
    }
    for (;;) {
        parser_skip_ws(p);
        CseJson *item = NULL;
        if (!parse_value(p, &item)) {
            cse_json_free(arr);
            return NULL;
        }
        if (arr->as.array.count == arr->as.array.capacity) {
            const size_t next = (arr->as.array.capacity == 0) ? 4 : arr->as.array.capacity * 2;
            CseJson **grown = (CseJson **)realloc(arr->as.array.items, next * sizeof(CseJson *));
            if (grown == NULL) {
                cse_json_free(item);
                cse_json_free(arr);
                parser_error(p, "out of memory");
                return NULL;
            }
            arr->as.array.items = grown;
            arr->as.array.capacity = next;
        }
        arr->as.array.items[arr->as.array.count++] = item;
        parser_skip_ws(p);
        if (p->pos >= p->length) {
            parser_error(p, "unterminated array");
            cse_json_free(arr);
            return NULL;
        }
        if (p->text[p->pos] == ']') {
            p->pos++;
            return arr;
        }
        if (p->text[p->pos] != ',') {
            parser_error(p, "expected ',' or ']' in array");
            cse_json_free(arr);
            return NULL;
        }
        p->pos++;
    }
}

static CseJson *parse_object(Parser *p)
{
    CseJson *obj = json_new(p, CSE_JSON_OBJECT);
    if (obj == NULL) return NULL;
    p->pos++; // {
    parser_skip_ws(p);
    if (p->pos < p->length && p->text[p->pos] == '}') {
        p->pos++;
        return obj;
    }
    for (;;) {
        parser_skip_ws(p);
        CseJsonString key = { 0 };
        if (!parse_string_raw(p, &key)) {
            cse_json_free(obj);
            return NULL;
        }
        for (size_t i = 0; i < obj->as.object.count; i++) {
            if (strcmp(obj->as.object.keys[i], key.data) == 0) {
                parser_error(p, "duplicate object key");
                free(key.data);
                cse_json_free(obj);
                return NULL;
            }
        }
        parser_skip_ws(p);
        if (p->pos >= p->length || p->text[p->pos] != ':') {
            parser_error(p, "expected ':' after object key");
            free(key.data);
            cse_json_free(obj);
            return NULL;
        }
        p->pos++;
        parser_skip_ws(p);
        CseJson *value = NULL;
        if (!parse_value(p, &value)) {
            free(key.data);
            cse_json_free(obj);
            return NULL;
        }
        if (obj->as.object.count == obj->as.object.capacity) {
            const size_t next = (obj->as.object.capacity == 0) ? 4 : obj->as.object.capacity * 2;
            char **grownKeys = (char **)realloc(obj->as.object.keys, next * sizeof(char *));
            if (grownKeys == NULL) {
                free(key.data);
                cse_json_free(value);
                cse_json_free(obj);
                parser_error(p, "out of memory");
                return NULL;
            }
            obj->as.object.keys = grownKeys;
            CseJson **grownValues = (CseJson **)realloc(obj->as.object.values, next * sizeof(CseJson *));
            if (grownValues == NULL) {
                free(key.data);
                cse_json_free(value);
                cse_json_free(obj);
                parser_error(p, "out of memory");
                return NULL;
            }
            obj->as.object.values = grownValues;
            obj->as.object.capacity = next;
        }
        const size_t index = obj->as.object.count++;
        obj->as.object.keys[index] = key.data;
        obj->as.object.values[index] = value;
        parser_skip_ws(p);
        if (p->pos >= p->length) {
            parser_error(p, "unterminated object");
            cse_json_free(obj);
            return NULL;
        }
        if (p->text[p->pos] == '}') {
            p->pos++;
            return obj;
        }
        if (p->text[p->pos] != ',') {
            parser_error(p, "expected ',' or '}' in object");
            cse_json_free(obj);
            return NULL;
        }
        p->pos++;
    }
}

static CseJson *parse_number(Parser *p)
{
    const size_t begin = p->pos;
    if (p->pos < p->length && p->text[p->pos] == '-') p->pos++;
    if (p->pos >= p->length) {
        parser_error(p, "truncated number");
        return NULL;
    }
    if (p->text[p->pos] == '0') {
        p->pos++;
        if (p->pos < p->length && isdigit((unsigned char)p->text[p->pos])) {
            parser_error(p, "leading zero in number");
            return NULL;
        }
    } else if (p->text[p->pos] >= '1' && p->text[p->pos] <= '9') {
        while (p->pos < p->length && isdigit((unsigned char)p->text[p->pos])) p->pos++;
    } else {
        parser_error(p, "invalid number");
        return NULL;
    }
    if (p->pos < p->length && p->text[p->pos] == '.') {
        p->pos++;
        if (p->pos >= p->length || !isdigit((unsigned char)p->text[p->pos])) {
            parser_error(p, "missing digits after decimal point");
            return NULL;
        }
        while (p->pos < p->length && isdigit((unsigned char)p->text[p->pos])) p->pos++;
    }
    if (p->pos < p->length && (p->text[p->pos] == 'e' || p->text[p->pos] == 'E')) {
        p->pos++;
        if (p->pos < p->length && (p->text[p->pos] == '+' || p->text[p->pos] == '-')) p->pos++;
        if (p->pos >= p->length || !isdigit((unsigned char)p->text[p->pos])) {
            parser_error(p, "missing exponent digits");
            return NULL;
        }
        while (p->pos < p->length && isdigit((unsigned char)p->text[p->pos])) p->pos++;
    }
    const size_t n = p->pos - begin;
    if (n >= 128) {
        parser_error(p, "number token too long");
        return NULL;
    }
    char tmp[128];
    memcpy(tmp, p->text + begin, n);
    tmp[n] = '\0';
    errno = 0;
    char *end = NULL;
    const double value = strtod(tmp, &end);
    if (end == tmp || *end != '\0' || errno == ERANGE || !isfinite(value)) {
        parser_error(p, "number out of range");
        return NULL;
    }
    CseJson *v = json_new(p, CSE_JSON_NUMBER);
    if (v != NULL) v->as.number = value;
    return v;
}

static bool parse_value(Parser *p, CseJson **out)
{
    parser_skip_ws(p);
    if (p->pos >= p->length) {
        parser_error(p, "unexpected end of input");
        return false;
    }
    if (p->depth >= 64) {
        parser_error(p, "maximum nesting depth exceeded");
        return false;
    }
    p->depth++;
    CseJson *value = NULL;
    const char c = p->text[p->pos];
    if (c == '{') {
        value = parse_object(p);
    } else if (c == '[') {
        value = parse_array(p);
    } else if (c == '"') {
        CseJsonString string = { 0 };
        if (parse_string_raw(p, &string)) {
            value = json_new(p, CSE_JSON_STRING);
            if (value != NULL) value->as.string = string;
            else free(string.data);
        }
    } else if (c == '-' || (c >= '0' && c <= '9')) {
        value = parse_number(p);
    } else if (p->pos + 4 <= p->length && strncmp(p->text + p->pos, "true", 4) == 0) {
        p->pos += 4;
        value = json_new(p, CSE_JSON_BOOL);
        if (value != NULL) value->as.boolean = true;
    } else if (p->pos + 5 <= p->length && strncmp(p->text + p->pos, "false", 5) == 0) {
        p->pos += 5;
        value = json_new(p, CSE_JSON_BOOL);
        if (value != NULL) value->as.boolean = false;
    } else if (p->pos + 4 <= p->length && strncmp(p->text + p->pos, "null", 4) == 0) {
        p->pos += 4;
        value = json_new(p, CSE_JSON_NULL);
    } else {
        parser_error(p, "unexpected token");
    }
    p->depth--;
    if (value == NULL) return false;
    *out = value;
    return true;
}

CseResult cse_json_parse(const char *text, size_t length, CseJson **outRoot, char *err, size_t errCap)
{
    if (outRoot != NULL) *outRoot = NULL;
    if (err != NULL && errCap > 0) err[0] = '\0';
    if (text == NULL || outRoot == NULL) {
        cse_set_error(err, errCap, "JSON: invalid argument");
        return CSE_ERR_INVALID_ARG;
    }
    Parser p = { text, text, length, 0, 0, err, errCap, false };
    CseJson *root = NULL;
    if (!parse_value(&p, &root)) return CSE_ERR_PARSE;
    parser_skip_ws(&p);
    if (p.pos != p.length) {
        parser_error(&p, "trailing content after top-level value");
        cse_json_free(root);
        return CSE_ERR_PARSE;
    }
    *outRoot = root;
    return CSE_OK;
}

CseResult cse_json_parse_file(const char *path, CseJson **outRoot, char *err, size_t errCap)
{
    if (outRoot != NULL) *outRoot = NULL;
    if (path == NULL || outRoot == NULL) {
        cse_set_error(err, errCap, "JSON: invalid argument");
        return CSE_ERR_INVALID_ARG;
    }
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        cse_set_error(err, errCap, "cannot open '%s'", path);
        return CSE_ERR_IO;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        cse_set_error(err, errCap, "cannot seek '%s'", path);
        return CSE_ERR_IO;
    }
    const long size = ftell(file);
    if (size < 0 || size > 16 * 1024 * 1024) {
        fclose(file);
        cse_set_error(err, errCap, "invalid or oversized JSON file '%s'", path);
        return CSE_ERR_IO;
    }
    rewind(file);
    char *data = (char *)malloc((size_t)size + 1);
    if (data == NULL) {
        fclose(file);
        cse_set_error(err, errCap, "out of memory reading '%s'", path);
        return CSE_ERR_OOM;
    }
    const size_t readBytes = fread(data, 1, (size_t)size, file);
    fclose(file);
    if (readBytes != (size_t)size) {
        free(data);
        cse_set_error(err, errCap, "short read on '%s'", path);
        return CSE_ERR_IO;
    }
    data[size] = '\0';
    const CseResult result = cse_json_parse(data, (size_t)size, outRoot, err, errCap);
    free(data);
    return result;
}

void cse_json_free(CseJson *value)
{
    if (value == NULL) return;
    switch (value->type) {
        case CSE_JSON_STRING:
            free(value->as.string.data);
            break;
        case CSE_JSON_ARRAY:
            for (size_t i = 0; i < value->as.array.count; i++) cse_json_free(value->as.array.items[i]);
            free(value->as.array.items);
            break;
        case CSE_JSON_OBJECT:
            for (size_t i = 0; i < value->as.object.count; i++) {
                free(value->as.object.keys[i]);
                cse_json_free(value->as.object.values[i]);
            }
            free(value->as.object.keys);
            free(value->as.object.values);
            break;
        default:
            break;
    }
    free(value);
}

CseJsonType cse_json_type(const CseJson *value)
{
    return (value == NULL) ? CSE_JSON_NULL : value->type;
}

bool cse_json_is_null(const CseJson *value)
{
    return value == NULL || value->type == CSE_JSON_NULL;
}

bool cse_json_bool(const CseJson *value, bool fallback)
{
    return (value != NULL && value->type == CSE_JSON_BOOL) ? value->as.boolean : fallback;
}

double cse_json_number(const CseJson *value, double fallback)
{
    return (value != NULL && value->type == CSE_JSON_NUMBER) ? value->as.number : fallback;
}

int cse_json_int(const CseJson *value, int fallback)
{
    if (value == NULL || value->type != CSE_JSON_NUMBER) return fallback;
    if (value->as.number < -2147483648.0 || value->as.number > 2147483647.0) return fallback;
    return (int)value->as.number;
}

float cse_json_float(const CseJson *value, float fallback)
{
    return (value != NULL && value->type == CSE_JSON_NUMBER) ? (float)value->as.number : fallback;
}

const char *cse_json_string(const CseJson *value, const char *fallback)
{
    return (value != NULL && value->type == CSE_JSON_STRING) ? value->as.string.data : fallback;
}

size_t cse_json_string_length(const CseJson *value)
{
    return (value != NULL && value->type == CSE_JSON_STRING) ? value->as.string.length : 0;
}

size_t cse_json_count(const CseJson *value)
{
    if (value == NULL) return 0;
    if (value->type == CSE_JSON_ARRAY) return value->as.array.count;
    if (value->type == CSE_JSON_OBJECT) return value->as.object.count;
    return 0;
}

const CseJson *cse_json_array_get(const CseJson *array, size_t index)
{
    if (array == NULL || array->type != CSE_JSON_ARRAY || index >= array->as.array.count) return NULL;
    return array->as.array.items[index];
}

const CseJson *cse_json_object_get(const CseJson *object, const char *key)
{
    if (object == NULL || object->type != CSE_JSON_OBJECT || key == NULL) return NULL;
    for (size_t i = 0; i < object->as.object.count; i++) {
        if (strcmp(object->as.object.keys[i], key) == 0) return object->as.object.values[i];
    }
    return NULL;
}
