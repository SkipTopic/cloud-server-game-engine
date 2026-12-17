#include "cse_data.h"

#include "cse_json.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static bool hash_actor_id_duplicate(const CseSceneConfig *scene, int current);

static bool copy_string(const CseJson *value, char *dst, size_t cap, const char *field, char *err, size_t errCap)
{
    if (value == NULL || cse_json_type(value) != CSE_JSON_STRING) {
        cse_set_error(err, errCap, "field '%s' must be a string", field);
        return false;
    }
    const char *s = cse_json_string(value, "");
    if (strlen(s) >= cap) {
        cse_set_error(err, errCap, "field '%s' is too long (max %zu bytes)", field, cap - 1);
        return false;
    }
    memcpy(dst, s, strlen(s) + 1);
    return true;
}

static bool req_string(const CseJson *obj, const char *key, char *dst, size_t cap, char *err, size_t errCap)
{
    char field[96];
    snprintf(field, sizeof(field), "%s", key);
    return copy_string(cse_json_object_get(obj, key), dst, cap, field, err, errCap);
}

static bool req_number(const CseJson *obj, const char *key, float lo, float hi, float *out, char *err, size_t errCap)
{
    const CseJson *v = cse_json_object_get(obj, key);
    if (cse_json_type(v) != CSE_JSON_NUMBER) {
        cse_set_error(err, errCap, "field '%s' must be a number", key);
        return false;
    }
    const double d = cse_json_number(v, 0.0);
    if (!isfinite(d) || d < lo || d > hi) {
        cse_set_error(err, errCap, "field '%s' out of range [%.3f, %.3f]", key, (double)lo, (double)hi);
        return false;
    }
    *out = (float)d;
    return true;
}

static bool opt_color(const CseJson *obj, const char *key, uint32_t fallback, uint32_t *out, char *err, size_t errCap)
{
    const CseJson *v = cse_json_object_get(obj, key);
    if (v == NULL) {
        *out = fallback;
        return true;
    }
    if (cse_json_type(v) != CSE_JSON_STRING || !cse_parse_hex_color(cse_json_string(v, ""), out)) {
        cse_set_error(err, errCap, "field '%s' must be a #RRGGBB color", key);
        return false;
    }
    return true;
}

static CsePalette default_palette(void)
{
    CsePalette p = {
        0x070A1D, 0x241441, 0x5B2E91,
        0x242A54, 0x3B4378, 0x586397,
        0x12162F, 0x8A95C9,
        0x7DE8FF, 0x2BB9E8,
        0x0C1026,
        0x11142E, 0x30345F
    };
    return p;
}

static bool parse_palette(const CseJson *root, CsePalette *out, char *err, size_t errCap)
{
    *out = default_palette();
    const CseJson *p = cse_json_object_get(root, "palette");
    if (p == NULL) return true;
    if (cse_json_type(p) != CSE_JSON_OBJECT) {
        cse_set_error(err, errCap, "palette must be an object");
        return false;
    }
    struct { const char *key; size_t offset; } fields[] = {
        { "sky_top", offsetof(CsePalette, skyTop) },
        { "sky_bottom", offsetof(CsePalette, skyBottom) },
        { "nebula", offsetof(CsePalette, nebula) },
        { "stone_dark", offsetof(CsePalette, stoneDark) },
        { "stone_mid", offsetof(CsePalette, stoneMid) },
        { "stone_light", offsetof(CsePalette, stoneLight) },
        { "seam", offsetof(CsePalette, seam) },
        { "rim", offsetof(CsePalette, rim) },
        { "rune", offsetof(CsePalette, rune) },
        { "rune_glow", offsetof(CsePalette, runeGlow) },
        { "crack", offsetof(CsePalette, crack) },
        { "rock_dark", offsetof(CsePalette, rockDark) },
        { "rock_light", offsetof(CsePalette, rockLight) }
    };
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
        uint32_t *slot = (uint32_t *)((char *)out + fields[i].offset);
        if (!opt_color(p, fields[i].key, *slot, slot, err, errCap)) return false;
    }
    return true;
}

CseResult cse_scene_parse_json(const CseJson *root, CseSceneConfig *out, char *err, size_t errCap)
{
    if (root == NULL || out == NULL) {
        cse_set_error(err, errCap, "scene: invalid argument");
        return CSE_ERR_INVALID_ARG;
    }
    if (err != NULL && errCap > 0) err[0] = '\0';
    memset(out, 0, sizeof(*out));
    if (cse_json_type(root) != CSE_JSON_OBJECT) {
        cse_set_error(err, errCap, "scene root must be an object");
        return CSE_ERR_FORMAT;
    }
    const int version = cse_json_int(cse_json_object_get(root, "version"), 0);
    if (version != 1) {
        cse_set_error(err, errCap, "unsupported scene version %d (expected 1)", version);
        return CSE_ERR_VERSION;
    }
    out->version = version;
    if (!req_string(root, "id", out->id, sizeof(out->id), err, errCap)) return CSE_ERR_FORMAT;
    if (!parse_palette(root, &out->palette, err, errCap)) return CSE_ERR_FORMAT;

    const CseJson *ui = cse_json_object_get(root, "ui");
    if (cse_json_type(ui) != CSE_JSON_OBJECT) {
        cse_set_error(err, errCap, "ui must be an object");
        return CSE_ERR_FORMAT;
    }
    struct { const char *key; char *dst; size_t cap; } uiFields[] = {
        { "title", out->ui.title, sizeof(out->ui.title) },
        { "subtitle", out->ui.subtitle, sizeof(out->ui.subtitle) },
        { "badge_desktop", out->ui.badgeDesktop, sizeof(out->ui.badgeDesktop) },
        { "badge_mobile", out->ui.badgeMobile, sizeof(out->ui.badgeMobile) },
        { "objective_title", out->ui.objectiveTitle, sizeof(out->ui.objectiveTitle) },
        { "objective_line", out->ui.objectiveLine, sizeof(out->ui.objectiveLine) },
        { "hint_desktop", out->ui.hintDesktop, sizeof(out->ui.hintDesktop) },
        { "hint_mobile", out->ui.hintMobile, sizeof(out->ui.hintMobile) },
        { "stage_badge", out->ui.stageBadge, sizeof(out->ui.stageBadge) },
        { "autoplay_label", out->ui.autoplayLabel, sizeof(out->ui.autoplayLabel) },
        { "interactive_label", out->ui.interactiveLabel, sizeof(out->ui.interactiveLabel) },
        { "ready_message", out->ui.readyMessage, sizeof(out->ui.readyMessage) }
    };
    for (size_t i = 0; i < sizeof(uiFields) / sizeof(uiFields[0]); i++) {
        if (!req_string(ui, uiFields[i].key, uiFields[i].dst, uiFields[i].cap, err, errCap)) return CSE_ERR_FORMAT;
    }

    const CseJson *cam = cse_json_object_get(root, "camera");
    if (cse_json_type(cam) != CSE_JSON_OBJECT) {
        cse_set_error(err, errCap, "camera must be an object");
        return CSE_ERR_FORMAT;
    }
    if (!req_number(cam, "yaw_deg", -360.0f, 360.0f, &out->camera.yawDeg, err, errCap) ||
        !req_number(cam, "pitch_deg", 15.0f, 80.0f, &out->camera.pitchDeg, err, errCap) ||
        !req_number(cam, "scale", 8.0f, 160.0f, &out->camera.scale, err, errCap) ||
        !req_number(cam, "origin_x", 0.0f, 4096.0f, &out->camera.originX, err, errCap) ||
        !req_number(cam, "origin_y", 0.0f, 4096.0f, &out->camera.originY, err, errCap) ||
        !req_number(cam, "arena_radius", 3.0f, 12.0f, &out->camera.arenaRadius, err, errCap) ||
        !req_number(cam, "depth_scale", 0.001f, 0.1f, &out->camera.depthScale, err, errCap)) {
        return CSE_ERR_FORMAT;
    }

    const CseJson *actors = cse_json_object_get(root, "actors");
    if (cse_json_type(actors) != CSE_JSON_ARRAY || cse_json_count(actors) < 1 || cse_json_count(actors) > CSE_MAX_ACTORS) {
        cse_set_error(err, errCap, "actors must be an array with 1..%d entries", CSE_MAX_ACTORS);
        return CSE_ERR_FORMAT;
    }
    out->actorCount = (int)cse_json_count(actors);
    for (int i = 0; i < out->actorCount; i++) {
        const CseJson *a = cse_json_array_get(actors, (size_t)i);
        CseActorDef *def = &out->actors[i];
        char field[80];
        if (cse_json_type(a) != CSE_JSON_OBJECT) {
            cse_set_error(err, errCap, "actors[%d] must be an object", i);
            return CSE_ERR_FORMAT;
        }
        snprintf(field, sizeof(field), "actors[%d].id", i);
        if (!copy_string(cse_json_object_get(a, "id"), def->id, sizeof(def->id), field, err, errCap)) return CSE_ERR_FORMAT;
        snprintf(field, sizeof(field), "actors[%d].archetype", i);
        if (!copy_string(cse_json_object_get(a, "archetype"), def->archetype, sizeof(def->archetype), field, err, errCap)) return CSE_ERR_FORMAT;
        snprintf(field, sizeof(field), "actors[%d].anim", i);
        if (!copy_string(cse_json_object_get(a, "anim"), def->anim, sizeof(def->anim), field, err, errCap)) return CSE_ERR_FORMAT;
        if (!req_number(a, "x", -20.0f, 20.0f, &def->x, err, errCap) ||
            !req_number(a, "z", -20.0f, 20.0f, &def->z, err, errCap) ||
            !req_number(a, "rot_deg", -720.0f, 720.0f, &def->rotDeg, err, errCap) ||
            !req_number(a, "scale", 0.3f, 3.0f, &def->scale, err, errCap) ||
            !req_number(a, "phase", 0.0f, 1000.0f, &def->phase, err, errCap)) {
            return CSE_ERR_FORMAT;
        }
        if (!opt_color(a, "color", 0, &def->color, err, errCap)) return CSE_ERR_FORMAT;
        def->movable = cse_json_bool(cse_json_object_get(a, "movable"), false);
        if (hash_actor_id_duplicate(out, i)) {
            cse_set_error(err, errCap, "duplicate actor id '%s'", def->id);
            return CSE_ERR_FORMAT;
        }
    }

    const CseJson *props = cse_json_object_get(root, "props");
    if (props != NULL && cse_json_type(props) != CSE_JSON_ARRAY) {
        cse_set_error(err, errCap, "props must be an array");
        return CSE_ERR_FORMAT;
    }
    const size_t propCount = (props == NULL) ? 0 : cse_json_count(props);
    if (propCount > CSE_MAX_PROPS) {
        cse_set_error(err, errCap, "too many props (max %d)", CSE_MAX_PROPS);
        return CSE_ERR_FORMAT;
    }
    out->propCount = (int)propCount;
    for (int i = 0; i < out->propCount; i++) {
        const CseJson *p = cse_json_array_get(props, (size_t)i);
        CsePropDef *def = &out->props[i];
        char field[80];
        if (cse_json_type(p) != CSE_JSON_OBJECT) {
            cse_set_error(err, errCap, "props[%d] must be an object", i);
            return CSE_ERR_FORMAT;
        }
        snprintf(field, sizeof(field), "props[%d].kind", i);
        if (!copy_string(cse_json_object_get(p, "kind"), def->kind, sizeof(def->kind), field, err, errCap)) return CSE_ERR_FORMAT;
        if (!req_number(p, "x", -20.0f, 20.0f, &def->x, err, errCap) ||
            !req_number(p, "z", -20.0f, 20.0f, &def->z, err, errCap) ||
            !req_number(p, "y", -5.0f, 10.0f, &def->y, err, errCap) ||
            !req_number(p, "scale", 0.1f, 5.0f, &def->scale, err, errCap) ||
            !req_number(p, "rot_deg", -720.0f, 720.0f, &def->rotDeg, err, errCap) ||
            !req_number(p, "phase", 0.0f, 1000.0f, &def->phase, err, errCap)) {
            return CSE_ERR_FORMAT;
        }
        if (!opt_color(p, "color", 0, &def->color, err, errCap)) return CSE_ERR_FORMAT;
    }

    const CseJson *tele = cse_json_object_get(root, "telegraphs");
    if (tele != NULL && cse_json_type(tele) != CSE_JSON_ARRAY) {
        cse_set_error(err, errCap, "telegraphs must be an array");
        return CSE_ERR_FORMAT;
    }
    const size_t teleCount = (tele == NULL) ? 0 : cse_json_count(tele);
    if (teleCount > CSE_MAX_TELEGRAPHS) {
        cse_set_error(err, errCap, "too many telegraphs (max %d)", CSE_MAX_TELEGRAPHS);
        return CSE_ERR_FORMAT;
    }
    out->telegraphCount = (int)teleCount;
    for (int i = 0; i < out->telegraphCount; i++) {
        const CseJson *t = cse_json_array_get(tele, (size_t)i);
        CseTelegraphDef *def = &out->telegraphs[i];
        char field[80];
        if (cse_json_type(t) != CSE_JSON_OBJECT) {
            cse_set_error(err, errCap, "telegraphs[%d] must be an object", i);
            return CSE_ERR_FORMAT;
        }
        snprintf(field, sizeof(field), "telegraphs[%d].id", i);
        if (!copy_string(cse_json_object_get(t, "id"), def->id, sizeof(def->id), field, err, errCap)) return CSE_ERR_FORMAT;
        snprintf(field, sizeof(field), "telegraphs[%d].kind", i);
        if (!copy_string(cse_json_object_get(t, "kind"), def->kind, sizeof(def->kind), field, err, errCap)) return CSE_ERR_FORMAT;
        if (!req_number(t, "x", -20.0f, 20.0f, &def->x, err, errCap) ||
            !req_number(t, "z", -20.0f, 20.0f, &def->z, err, errCap) ||
            !req_number(t, "radius", 0.2f, 5.0f, &def->radius, err, errCap) ||
            !req_number(t, "period", 0.2f, 120.0f, &def->period, err, errCap) ||
            !req_number(t, "phase", 0.0f, 1000.0f, &def->phase, err, errCap)) {
            return CSE_ERR_FORMAT;
        }
        if (!opt_color(t, "color", 0xFF5A57u, &def->color, err, errCap)) return CSE_ERR_FORMAT;
    }

    const CseJson *particles = cse_json_object_get(root, "particles");
    if (particles != NULL) {
        if (cse_json_type(particles) != CSE_JSON_OBJECT) {
            cse_set_error(err, errCap, "particles must be an object");
            return CSE_ERR_FORMAT;
        }
        float count = 64.0f;
        if (!req_number(particles, "count", 0.0f, 256.0f, &count, err, errCap) ||
            !req_number(particles, "speed", 0.0f, 10.0f, &out->particles.speed, err, errCap)) return CSE_ERR_FORMAT;
        out->particles.count = (int)count;
        if (!opt_color(particles, "color_a", 0x72F7FFu, &out->particles.colorA, err, errCap) ||
            !opt_color(particles, "color_b", 0xFFD27Au, &out->particles.colorB, err, errCap)) return CSE_ERR_FORMAT;
        out->particles.seed = (uint32_t)cse_json_int(cse_json_object_get(particles, "seed"), 1337);
    } else {
        out->particles.count = 64;
        out->particles.speed = 1.0f;
        out->particles.colorA = 0x72F7FFu;
        out->particles.colorB = 0xFFD27Au;
        out->particles.seed = 1337;
    }
    return CSE_OK;
}

static bool hash_actor_id_duplicate(const CseSceneConfig *scene, int current)
{
    for (int i = 0; i < current; i++) {
        if (strcmp(scene->actors[i].id, scene->actors[current].id) == 0) return true;
    }
    return false;
}

CseResult cse_scene_load(const char *path, CseSceneConfig *out, char *err, size_t errCap)
{
    if (path == NULL || out == NULL) {
        cse_set_error(err, errCap, "scene: invalid argument");
        return CSE_ERR_INVALID_ARG;
    }
    CseJson *root = NULL;
    const CseResult r = cse_json_parse_file(path, &root, err, errCap);
    if (r != CSE_OK) return r;
    const CseResult parsed = cse_scene_parse_json(root, out, err, errCap);
    cse_json_free(root);
    return parsed;
}

int cse_dialogue_find_node(const CseDialogue *dialogue, const char *id)
{
    if (dialogue == NULL || id == NULL) return -1;
    for (int i = 0; i < dialogue->nodeCount; i++) {
        if (strcmp(dialogue->nodes[i].id, id) == 0) return i;
    }
    return -1;
}

static bool read_target_name(const CseJson *value, const char *field, char *name, size_t cap, char *err, size_t errCap)
{
    if (value == NULL || cse_json_type(value) == CSE_JSON_NULL) {
        name[0] = '\0';
        return true;
    }
    if (cse_json_type(value) != CSE_JSON_STRING) {
        cse_set_error(err, errCap, "field '%s' must be a node id or null", field);
        return false;
    }
    const char *s = cse_json_string(value, "");
    if (strlen(s) >= cap) {
        cse_set_error(err, errCap, "field '%s' node id is too long", field);
        return false;
    }
    memcpy(name, s, strlen(s) + 1);
    return true;
}

CseResult cse_dialogue_parse_json(const CseJson *root, CseDialogue *out, char *err, size_t errCap)
{
    if (root == NULL || out == NULL) {
        cse_set_error(err, errCap, "dialogue: invalid argument");
        return CSE_ERR_INVALID_ARG;
    }
    if (err != NULL && errCap > 0) err[0] = '\0';
    memset(out, 0, sizeof(*out));
    if (cse_json_type(root) != CSE_JSON_OBJECT) {
        cse_set_error(err, errCap, "dialogue root must be an object");
        return CSE_ERR_FORMAT;
    }
    const int version = cse_json_int(cse_json_object_get(root, "version"), 0);
    if (version != 1) {
        cse_set_error(err, errCap, "unsupported dialogue version %d (expected 1)", version);
        return CSE_ERR_VERSION;
    }
    out->version = version;
    if (!req_string(root, "id", out->id, sizeof(out->id), err, errCap)) return CSE_ERR_FORMAT;
    char startId[32];
    if (!req_string(root, "start", startId, sizeof(startId), err, errCap)) return CSE_ERR_FORMAT;
    const CseJson *nodes = cse_json_object_get(root, "nodes");
    if (cse_json_type(nodes) != CSE_JSON_ARRAY || cse_json_count(nodes) < 1 || cse_json_count(nodes) > CSE_MAX_DIALOGUE_NODES) {
        cse_set_error(err, errCap, "nodes must be an array with 1..%d entries", CSE_MAX_DIALOGUE_NODES);
        return CSE_ERR_FORMAT;
    }
    out->nodeCount = (int)cse_json_count(nodes);
    char nextNames[CSE_MAX_DIALOGUE_NODES][32];
    char choiceNextNames[CSE_MAX_DIALOGUE_NODES][CSE_MAX_DIALOGUE_CHOICES][32];
    memset(nextNames, 0, sizeof(nextNames));
    memset(choiceNextNames, 0, sizeof(choiceNextNames));
    for (int i = 0; i < out->nodeCount; i++) {
        const CseJson *node = cse_json_array_get(nodes, (size_t)i);
        CseDialogueNode *dst = &out->nodes[i];
        dst->next = -1;
        char field[96];
        if (cse_json_type(node) != CSE_JSON_OBJECT) {
            cse_set_error(err, errCap, "nodes[%d] must be an object", i);
            return CSE_ERR_FORMAT;
        }
        snprintf(field, sizeof(field), "nodes[%d].id", i);
        if (!copy_string(cse_json_object_get(node, "id"), dst->id, sizeof(dst->id), field, err, errCap)) return CSE_ERR_FORMAT;
        if (cse_dialogue_find_node(out, dst->id) != i || dst->id[0] == '\0') {
            cse_set_error(err, errCap, "nodes[%d] has an empty or duplicate id", i);
            return CSE_ERR_FORMAT;
        }
        snprintf(field, sizeof(field), "nodes[%d].speaker", i);
        if (!copy_string(cse_json_object_get(node, "speaker"), dst->speaker, sizeof(dst->speaker), field, err, errCap)) return CSE_ERR_FORMAT;
        snprintf(field, sizeof(field), "nodes[%d].text", i);
        if (!copy_string(cse_json_object_get(node, "text"), dst->text, sizeof(dst->text), field, err, errCap)) return CSE_ERR_FORMAT;
        snprintf(field, sizeof(field), "nodes[%d].choices", i);
        const CseJson *choices = cse_json_object_get(node, "choices");
        if (choices != NULL) {
            if (cse_json_type(choices) != CSE_JSON_ARRAY || cse_json_count(choices) > CSE_MAX_DIALOGUE_CHOICES) {
                cse_set_error(err, errCap, "%s must be an array with at most %d entries", field, CSE_MAX_DIALOGUE_CHOICES);
                return CSE_ERR_FORMAT;
            }
            dst->choiceCount = (int)cse_json_count(choices);
            for (int c = 0; c < dst->choiceCount; c++) {
                const CseJson *choice = cse_json_array_get(choices, (size_t)c);
                if (cse_json_type(choice) != CSE_JSON_OBJECT) {
                    cse_set_error(err, errCap, "nodes[%d].choices[%d] must be an object", i, c);
                    return CSE_ERR_FORMAT;
                }
                snprintf(field, sizeof(field), "nodes[%d].choices[%d].text", i, c);
                if (!copy_string(cse_json_object_get(choice, "text"), dst->choices[c].text, sizeof(dst->choices[c].text), field, err, errCap)) return CSE_ERR_FORMAT;
                snprintf(field, sizeof(field), "nodes[%d].choices[%d].next", i, c);
                if (!read_target_name(cse_json_object_get(choice, "next"), field, choiceNextNames[i][c], sizeof(choiceNextNames[i][c]), err, errCap)) return CSE_ERR_FORMAT;
            }
        }
        if (dst->choiceCount == 0) {
            snprintf(field, sizeof(field), "nodes[%d].next", i);
            if (!read_target_name(cse_json_object_get(node, "next"), field, nextNames[i], sizeof(nextNames[i]), err, errCap)) return CSE_ERR_FORMAT;
        }
    }
    // Resolve jumps only after every node id has been registered.
    for (int i = 0; i < out->nodeCount; i++) {
        CseDialogueNode *dst = &out->nodes[i];
        if (dst->choiceCount == 0) {
            if (nextNames[i][0] != '\0') {
                dst->next = cse_dialogue_find_node(out, nextNames[i]);
                if (dst->next < 0) {
                    cse_set_error(err, errCap, "nodes[%d].next references unknown node '%s'", i, nextNames[i]);
                    return CSE_ERR_FORMAT;
                }
            }
        } else {
            for (int c = 0; c < dst->choiceCount; c++) {
                if (choiceNextNames[i][c][0] == '\0') {
                    dst->choices[c].next = -1;
                } else {
                    dst->choices[c].next = cse_dialogue_find_node(out, choiceNextNames[i][c]);
                    if (dst->choices[c].next < 0) {
                        cse_set_error(err, errCap, "nodes[%d].choices[%d].next references unknown node '%s'", i, c, choiceNextNames[i][c]);
                        return CSE_ERR_FORMAT;
                    }
                }
            }
        }
    }
    out->start = cse_dialogue_find_node(out, startId);
    if (out->start < 0) {
        cse_set_error(err, errCap, "start node '%s' does not exist", startId);
        return CSE_ERR_FORMAT;
    }
    return CSE_OK;
}

CseResult cse_dialogue_load(const char *path, CseDialogue *out, char *err, size_t errCap)
{
    if (path == NULL || out == NULL) {
        cse_set_error(err, errCap, "dialogue: invalid argument");
        return CSE_ERR_INVALID_ARG;
    }
    CseJson *root = NULL;
    const CseResult r = cse_json_parse_file(path, &root, err, errCap);
    if (r != CSE_OK) return r;
    const CseResult parsed = cse_dialogue_parse_json(root, out, err, errCap);
    cse_json_free(root);
    return parsed;
}
