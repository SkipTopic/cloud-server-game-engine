#ifndef CSE_JSON_H
#define CSE_JSON_H

#include "cse_common.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum CseJsonType {
    CSE_JSON_NULL = 0,
    CSE_JSON_BOOL,
    CSE_JSON_NUMBER,
    CSE_JSON_STRING,
    CSE_JSON_ARRAY,
    CSE_JSON_OBJECT
} CseJsonType;

typedef struct CseJson CseJson;

CseResult cse_json_parse(const char *text, size_t length, CseJson **outRoot, char *err, size_t errCap);
CseResult cse_json_parse_file(const char *path, CseJson **outRoot, char *err, size_t errCap);
void cse_json_free(CseJson *value);

CseJsonType cse_json_type(const CseJson *value);
bool cse_json_is_null(const CseJson *value);
bool cse_json_bool(const CseJson *value, bool fallback);
double cse_json_number(const CseJson *value, double fallback);
int cse_json_int(const CseJson *value, int fallback);
float cse_json_float(const CseJson *value, float fallback);
const char *cse_json_string(const CseJson *value, const char *fallback);
size_t cse_json_string_length(const CseJson *value);
size_t cse_json_count(const CseJson *value);
const CseJson *cse_json_array_get(const CseJson *array, size_t index);
const CseJson *cse_json_object_get(const CseJson *object, const char *key);

#ifdef __cplusplus
}
#endif

#endif
