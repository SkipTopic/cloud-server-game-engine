/*
 * cse_data tests: the real demo_scene.json / demo_dialogue.json resources,
 * minimal constructed documents (defaults, optional fields), and rejection of
 * wrong versions, missing / mistyped fields, duplicate ids, bad ranges and
 * unknown dialogue jump targets.
 */
#include "cse_data.h"
#include "cse_json.h"
#include "test_util.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MIN_ACTOR \
    "{\"id\":\"a\",\"archetype\":\"blade\",\"anim\":\"hero\",\"x\":0,\"z\":0,\"rot_deg\":0,\"scale\":1,\"phase\":0}"
#define MIN_ACTORS "[" MIN_ACTOR "]"
#define MIN_UI \
    "\"ui\":{\"title\":\"T\",\"subtitle\":\"S\",\"badge_desktop\":\"D\",\"badge_mobile\":\"M\"," \
    "\"objective_title\":\"OT\",\"objective_line\":\"OL\",\"hint_desktop\":\"HD\",\"hint_mobile\":\"HM\"," \
    "\"stage_badge\":\"SB\",\"autoplay_label\":\"AL\",\"interactive_label\":\"IL\",\"ready_message\":\"RM\"}"
#define MIN_CAMERA \
    "\"camera\":{\"yaw_deg\":45,\"pitch_deg\":38,\"scale\":50,\"origin_x\":480,\"origin_y\":274," \
    "\"arena_radius\":6.4,\"depth_scale\":0.015625}"
#define MIN_SCENE "{\"version\":1,\"id\":\"unit_scene\"," MIN_UI "," MIN_CAMERA ",\"actors\":" MIN_ACTORS "}"

#define DLG_NODE_A "{\"id\":\"a\",\"speaker\":\"甲\",\"text\":\"第一句\",\"next\":\"b\"}"
#define DLG_NODE_B "{\"id\":\"b\",\"speaker\":\"乙\",\"text\":\"第二句\",\"next\":null}"
#define MIN_NODES "\"nodes\":[" DLG_NODE_A "," DLG_NODE_B "]"
#define MIN_DLG "{\"version\":1,\"id\":\"unit_talk\",\"start\":\"a\"," MIN_NODES "}"

#define CHOICE_LIST \
    "\"choices\":[{\"text\":\"去 b\",\"next\":\"b\"},{\"text\":\"结束\",\"next\":null}]"
#define CHOICE_NODE_A "{\"id\":\"a\",\"speaker\":\"甲\",\"text\":\"选一个\"," CHOICE_LIST "}"
#define CHOICE_NODE_B "{\"id\":\"b\",\"speaker\":\"乙\",\"text\":\"结局\",\"next\":null}"
#define CHOICE_DLG "{\"version\":1,\"id\":\"unit_talk\",\"start\":\"a\",\"nodes\":[" CHOICE_NODE_A "," CHOICE_NODE_B "]}"

static bool replace_once(const char *src, const char *needle, const char *replacement, char *dst, size_t cap)
{
    const char *hit = strstr(src, needle);
    if (hit == NULL) return false;
    const size_t prefix = (size_t)(hit - src);
    const size_t needleLen = strlen(needle);
    const size_t replLen = strlen(replacement);
    const size_t restLen = strlen(hit + needleLen);
    if (prefix + replLen + restLen + 1 > cap) return false;
    memcpy(dst, src, prefix);
    memcpy(dst + prefix, replacement, replLen);
    memcpy(dst + prefix + replLen, hit + needleLen, restLen + 1);
    return true;
}

static bool parse_root(const char *text, CseJson **outRoot, const char *label)
{
    char err[256] = { 0 };
    const CseResult r = cse_json_parse(text, strlen(text), outRoot, err, sizeof(err));
    if (r != CSE_OK || *outRoot == NULL) {
        TEST_CHECK(0, "%s: test JSON must parse first (got %s, %s)", label, cse_result_string(r), err);
        cse_json_free(*outRoot);
        *outRoot = NULL;
        return false;
    }
    return true;
}

static void expect_scene_bad(const char *json, CseResult expected, const char *errNeedle, const char *label)
{
    CseJson *root = NULL;
    if (!parse_root(json, &root, label)) return;
    CseSceneConfig scene;
    char err[256] = { 0 };
    const CseResult r = cse_scene_parse_json(root, &scene, err, sizeof(err));
    const bool rejected = r == expected && err[0] != '\0';
    const bool needleOk = errNeedle == NULL || strstr(err, errNeedle) != NULL;
    TEST_CHECK(rejected && needleOk, "%s: scene rejected with %s%s%s%s", label, cse_result_string(expected),
               errNeedle != NULL ? " mentioning '" : "", errNeedle != NULL ? errNeedle : "", errNeedle != NULL ? "'" : "");
    if (!(rejected && needleOk)) printf("         result=%s err=\"%s\"\n", cse_result_string(r), err);
    cse_json_free(root);
}

static void expect_dialogue_bad(const char *json, CseResult expected, const char *errNeedle, const char *label)
{
    CseJson *root = NULL;
    if (!parse_root(json, &root, label)) return;
    CseDialogue dialogue;
    char err[256] = { 0 };
    const CseResult r = cse_dialogue_parse_json(root, &dialogue, err, sizeof(err));
    const bool rejected = r == expected && err[0] != '\0';
    const bool needleOk = errNeedle == NULL || strstr(err, errNeedle) != NULL;
    TEST_CHECK(rejected && needleOk, "%s: dialogue rejected with %s%s%s%s", label, cse_result_string(expected),
               errNeedle != NULL ? " mentioning '" : "", errNeedle != NULL ? errNeedle : "", errNeedle != NULL ? "'" : "");
    if (!(rejected && needleOk)) printf("         result=%s err=\"%s\"\n", cse_result_string(r), err);
    cse_json_free(root);
}

static void expect_scene_variant(const char *label, const char *needle, const char *replacement, CseResult expected,
                                 const char *errNeedle)
{
    char buf[4096];
    if (!replace_once(MIN_SCENE, needle, replacement, buf, sizeof(buf))) {
        TEST_CHECK(0, "%s: test setup could not find scene fragment \"%s\"", label, needle);
        return;
    }
    expect_scene_bad(buf, expected, errNeedle, label);
}

static void expect_dialogue_variant(const char *base, const char *label, const char *needle, const char *replacement,
                                    CseResult expected, const char *errNeedle)
{
    char buf[4096];
    if (!replace_once(base, needle, replacement, buf, sizeof(buf))) {
        TEST_CHECK(0, "%s: test setup could not find dialogue fragment \"%s\"", label, needle);
        return;
    }
    expect_dialogue_bad(buf, expected, errNeedle, label);
}

static bool parse_scene_text(const char *json, CseSceneConfig *out, const char *label)
{
    CseJson *root = NULL;
    if (!parse_root(json, &root, label)) return false;
    char err[256] = { 0 };
    const CseResult r = cse_scene_parse_json(root, out, err, sizeof(err));
    TEST_CHECK(r == CSE_OK, "%s: scene parses successfully (got %s, %s)", label, cse_result_string(r), err);
    cse_json_free(root);
    return r == CSE_OK;
}

static bool parse_dialogue_text(const char *json, CseDialogue *out, const char *label)
{
    CseJson *root = NULL;
    if (!parse_root(json, &root, label)) return false;
    char err[256] = { 0 };
    const CseResult r = cse_dialogue_parse_json(root, out, err, sizeof(err));
    TEST_CHECK(r == CSE_OK, "%s: dialogue parses successfully (got %s, %s)", label, cse_result_string(r), err);
    cse_json_free(root);
    return r == CSE_OK;
}

static void test_minimal_positive(void)
{
    test_section("minimal constructed scene: defaults and optional fields");
    CseSceneConfig s;
    memset(&s, 0x5A, sizeof(s));
    if (parse_scene_text(MIN_SCENE, &s, "minimal scene")) {
        TEST_CHECK_INT(s.version, 1, "version 1");
        TEST_CHECK_STR(s.id, "unit_scene", "scene id");
        TEST_CHECK_INT(s.actorCount, 1, "one actor");
        TEST_CHECK_INT(s.propCount, 0, "props default to zero");
        TEST_CHECK_INT(s.telegraphCount, 0, "telegraphs default to zero");
        TEST_CHECK_STR(s.actors[0].id, "a", "actor id");
        TEST_CHECK_STR(s.actors[0].archetype, "blade", "actor archetype");
        TEST_CHECK_STR(s.actors[0].anim, "hero", "actor anim");
        TEST_CHECK(s.actors[0].x == 0.0f && s.actors[0].z == 0.0f && s.actors[0].rotDeg == 0.0f, "actor position/rotation parsed");
        TEST_CHECK(s.actors[0].scale == 1.0f && s.actors[0].phase == 0.0f, "actor scale/phase parsed");
        TEST_CHECK(s.actors[0].color == 0 && !s.actors[0].movable, "optional actor colour defaults to 0 and movable to false");
        TEST_CHECK(s.camera.yawDeg == 45.0f && s.camera.pitchDeg == 38.0f && s.camera.scale == 50.0f, "camera yaw/pitch/scale parsed");
        TEST_CHECK(s.camera.originX == 480.0f && s.camera.originY == 274.0f && s.camera.arenaRadius == 6.4f &&
                       s.camera.depthScale == 0.015625f,
                   "camera origin/arena/depth parsed");
        TEST_CHECK(s.palette.skyTop == 0x070A1Du && s.palette.skyBottom == 0x241441u && s.palette.nebula == 0x5B2E91u,
                   "palette defaults: sky_top/sky_bottom/nebula");
        TEST_CHECK(s.palette.stoneDark == 0x242A54u && s.palette.stoneMid == 0x3B4378u && s.palette.stoneLight == 0x586397u,
                   "palette defaults: stone tones");
        TEST_CHECK(s.palette.seam == 0x12162Fu && s.palette.rim == 0x8A95C9u && s.palette.rune == 0x7DE8FFu && s.palette.runeGlow == 0x2BB9E8u,
                   "palette defaults: seam/rim/rune");
        TEST_CHECK(s.palette.crack == 0x0C1026u && s.palette.rockDark == 0x11142Eu && s.palette.rockLight == 0x30345Fu,
                   "palette defaults: crack/rock tones");
        TEST_CHECK(s.particles.count == 64 && s.particles.speed == 1.0f, "particle defaults: 64 particles at speed 1.0");
        TEST_CHECK(s.particles.colorA == 0x72F7FFu && s.particles.colorB == 0xFFD27Au && s.particles.seed == 1337u,
                   "particle defaults: colours and seed 1337");
        TEST_CHECK_STR(s.ui.title, "T", "ui title");
        TEST_CHECK_STR(s.ui.readyMessage, "RM", "ui ready_message");
    }

    /* Optional palette entries keep defaults for missing keys; hex without '#' works. */
    char buf[4096];
    if (replace_once(MIN_SCENE, "\"id\":\"unit_scene\",",
                     "\"id\":\"unit_scene\",\"palette\":{\"sky_top\":\"#010203\",\"rune\":\"7DE8FF\"},", buf, sizeof(buf))) {
        CseSceneConfig p;
        if (parse_scene_text(buf, &p, "palette partial override")) {
            TEST_CHECK(p.palette.skyTop == 0x010203u, "palette.sky_top override parsed (#010203)");
            TEST_CHECK(p.palette.rune == 0x7DE8FFu, "palette.rune override parsed without '#' (7DE8FF)");
            TEST_CHECK(p.palette.stoneMid == 0x3B4378u, "unmentioned palette entry keeps its default");
        }
    } else {
        TEST_CHECK(0, "test setup: could not inject palette override");
    }

    /* Optional actor colour/movable and unknown extra keys. */
    if (replace_once(MIN_SCENE, "\"phase\":0}]}",
                     "\"phase\":0,\"color\":\"#36E4D2\",\"movable\":true}]}", buf, sizeof(buf))) {
        CseSceneConfig a;
        if (parse_scene_text(buf, &a, "actor optional fields")) {
            TEST_CHECK(a.actors[0].color == 0x36E4D2u, "actor optional colour parsed (#36E4D2)");
            TEST_CHECK(a.actors[0].movable, "actor optional movable=true parsed");
        }
    } else {
        TEST_CHECK(0, "test setup: could not inject actor optional fields");
    }
    if (replace_once(MIN_SCENE, "\"id\":\"unit_scene\",", "\"id\":\"unit_scene\",\"extra\":{\"ignored\":[1,2,3]},", buf, sizeof(buf))) {
        CseSceneConfig e;
        (void)parse_scene_text(buf, &e, "unknown top-level keys are ignored");
    } else {
        TEST_CHECK(0, "test setup: could not inject unknown key");
    }

    test_section("minimal constructed dialogue: next/choice resolution");
    CseDialogue d;
    memset(&d, 0x5A, sizeof(d));
    if (parse_dialogue_text(MIN_DLG, &d, "minimal dialogue")) {
        TEST_CHECK_INT(d.version, 1, "dialogue version 1");
        TEST_CHECK_STR(d.id, "unit_talk", "dialogue id");
        TEST_CHECK_INT(d.start, 0, "start resolves to node index 0");
        TEST_CHECK_INT(d.nodeCount, 2, "two dialogue nodes");
        TEST_CHECK_STR(d.nodes[0].id, "a", "node id a");
        TEST_CHECK_STR(d.nodes[0].speaker, "甲", "Chinese speaker copied as UTF-8");
        TEST_CHECK_STR(d.nodes[0].text, "第一句", "Chinese text copied as UTF-8");
        TEST_CHECK_INT(d.nodes[0].next, 1, "nodes[0].next resolves to index 1");
        TEST_CHECK_INT(d.nodes[0].choiceCount, 0, "plain node has no choices");
        TEST_CHECK_INT(d.nodes[1].next, -1, "JSON null next resolves to -1 (terminate)");
        TEST_CHECK_INT(d.start, cse_dialogue_find_node(&d, "a"), "find_node(\"a\") == start");
        TEST_CHECK_INT(cse_dialogue_find_node(&d, "b"), 1, "find_node(\"b\") == 1");
        TEST_CHECK_INT(cse_dialogue_find_node(&d, "missing"), -1, "find_node(unknown) == -1");
        TEST_CHECK_INT(cse_dialogue_find_node(&d, NULL), -1, "find_node(NULL id) == -1");
        TEST_CHECK_INT(cse_dialogue_find_node(NULL, "a"), -1, "find_node(NULL dialogue) == -1");
    }

    /* Omitting the trailing "next" field also terminates the dialogue. */
    if (replace_once(MIN_DLG, ",\"next\":null", "", buf, sizeof(buf))) {
        CseDialogue t;
        if (parse_dialogue_text(buf, &t, "absent next field terminates")) {
            TEST_CHECK_INT(t.nodes[1].next, -1, "missing next defaults to -1");
        }
    } else {
        TEST_CHECK(0, "test setup: could not remove node b next");
    }
    /* Empty-string next is treated as terminating as well. */
    if (replace_once(MIN_DLG, "\"next\":\"b\"", "\"next\":\"\"", buf, sizeof(buf))) {
        CseDialogue t;
        if (parse_dialogue_text(buf, &t, "empty next string terminates")) {
            TEST_CHECK_INT(t.nodes[0].next, -1, "empty next string resolves to -1");
        }
    } else {
        TEST_CHECK(0, "test setup: could not replace next with empty string");
    }

    CseDialogue c;
    memset(&c, 0x5A, sizeof(c));
    if (parse_dialogue_text(CHOICE_DLG, &c, "choice dialogue")) {
        TEST_CHECK_INT(c.nodeCount, 2, "choice dialogue has two nodes");
        TEST_CHECK_INT(c.nodes[0].choiceCount, 2, "node a has two choices");
        TEST_CHECK_STR(c.nodes[0].choices[0].text, "去 b", "choice 0 text");
        TEST_CHECK_STR(c.nodes[0].choices[1].text, "结束", "choice 1 text");
        TEST_CHECK_INT(c.nodes[0].choices[0].next, 1, "choice 0 jumps to node b (index 1)");
        TEST_CHECK_INT(c.nodes[0].choices[1].next, -1, "choice 1 with null next terminates (-1)");
        TEST_CHECK_INT(c.nodes[1].next, -1, "node b terminates");
    }
}

static void test_scene_rejections(void)
{
    test_section("scene semantic rejections (version, missing fields, ranges, duplicates)");
    expect_scene_variant("scene version 2", "\"version\":1", "\"version\":2", CSE_ERR_VERSION, "version");
    expect_scene_variant("scene missing version", "\"version\":1,", "", CSE_ERR_VERSION, "version");
    expect_scene_variant("scene version as string", "\"version\":1", "\"version\":\"1\"", CSE_ERR_VERSION, "version");
    expect_scene_bad("[]", CSE_ERR_FORMAT, "object", "scene root is an array");
    expect_scene_variant("scene missing id", "\"id\":\"unit_scene\",", "", CSE_ERR_FORMAT, "'id'");
    expect_scene_variant("scene missing ui", MIN_UI ",", "", CSE_ERR_FORMAT, "ui");
    expect_scene_variant("scene ui wrong type", MIN_UI, "\"ui\":[]", CSE_ERR_FORMAT, "ui");
    expect_scene_variant("scene ui missing subtitle", "\"subtitle\":\"S\",", "", CSE_ERR_FORMAT, "subtitle");
    expect_scene_variant("scene missing camera", MIN_CAMERA ",", "", CSE_ERR_FORMAT, "camera");
    expect_scene_variant("scene missing camera.depth_scale", ",\"depth_scale\":0.015625", "", CSE_ERR_FORMAT, "depth_scale");
    expect_scene_variant("scene camera yaw out of range", "\"yaw_deg\":45", "\"yaw_deg\":999", CSE_ERR_FORMAT, "yaw_deg");
    expect_scene_variant("scene camera pitch out of range", "\"pitch_deg\":38", "\"pitch_deg\":5", CSE_ERR_FORMAT, "pitch_deg");
    expect_scene_variant("scene camera scale out of range", "\"scale\":50", "\"scale\":500", CSE_ERR_FORMAT, "scale");
    expect_scene_variant("scene camera scale wrong type", "\"scale\":50", "\"scale\":\"50\"", CSE_ERR_FORMAT, "scale");
    expect_scene_variant("scene actors empty", "\"actors\":" MIN_ACTORS, "\"actors\":[]", CSE_ERR_FORMAT, "actors");
    expect_scene_variant("scene actors wrong type", "\"actors\":" MIN_ACTORS, "\"actors\":{}", CSE_ERR_FORMAT, "actors");
    expect_scene_variant("scene actor missing anim", "\"anim\":\"hero\",", "", CSE_ERR_FORMAT, "anim");
    expect_scene_variant("scene actor missing id", "\"id\":\"a\",", "", CSE_ERR_FORMAT, "actors[0].id");
    expect_scene_variant("scene actor x out of range", "\"x\":0,\"z\":0", "\"x\":99,\"z\":0", CSE_ERR_FORMAT, "x");
    expect_scene_variant("scene actor phase wrong type", "\"phase\":0", "\"phase\":\"zero\"", CSE_ERR_FORMAT, "phase");
    expect_scene_variant("scene duplicate actor id", "\"actors\":" MIN_ACTORS,
                         "\"actors\":[" MIN_ACTOR "," MIN_ACTOR "]", CSE_ERR_FORMAT, "duplicate");
    expect_scene_variant("scene actor bad colour", "\"phase\":0}]}", "\"phase\":0,\"color\":\"red\"}]}", CSE_ERR_FORMAT, "color");
    expect_scene_variant("scene palette wrong type", "\"id\":\"unit_scene\",", "\"id\":\"unit_scene\",\"palette\":[],",
                         CSE_ERR_FORMAT, "palette");
    expect_scene_variant("scene palette bad colour", "\"id\":\"unit_scene\",",
                         "\"id\":\"unit_scene\",\"palette\":{\"sky_top\":\"#GG0000\"},", CSE_ERR_FORMAT, "sky_top");
    expect_scene_variant("scene props wrong type", "\"id\":\"unit_scene\",", "\"id\":\"unit_scene\",\"props\":{},",
                         CSE_ERR_FORMAT, "props");
    expect_scene_variant("scene particles missing speed", "\"id\":\"unit_scene\",",
                         "\"id\":\"unit_scene\",\"particles\":{\"count\":8},", CSE_ERR_FORMAT, "speed");

    /* Invalid API arguments. */
    CseSceneConfig s;
    char err[256] = { 0 };
    CseJson *root = NULL;
    if (parse_root(MIN_SCENE, &root, "null-argument setup")) {
        TEST_CHECK_INT(cse_scene_parse_json(NULL, &s, err, sizeof(err)), CSE_ERR_INVALID_ARG, "scene parse(root=NULL) -> INVALID_ARG");
        TEST_CHECK_INT(cse_scene_parse_json(root, NULL, err, sizeof(err)), CSE_ERR_INVALID_ARG, "scene parse(out=NULL) -> INVALID_ARG");
        cse_json_free(root);
    }
    TEST_CHECK_INT(cse_scene_load(NULL, &s, err, sizeof(err)), CSE_ERR_INVALID_ARG, "scene load(path=NULL) -> INVALID_ARG");
    TEST_CHECK_INT(cse_scene_load("resources/data/demo_scene.json", NULL, err, sizeof(err)), CSE_ERR_INVALID_ARG,
                   "scene load(out=NULL) -> INVALID_ARG");
    err[0] = '\0';
    TEST_CHECK_INT(cse_scene_load("resources/data/definitely_missing_scene.json", &s, err, sizeof(err)), CSE_ERR_IO,
                   "scene load(missing file) -> CSE_ERR_IO");
    TEST_CHECK(err[0] != '\0', "missing scene file reports an error");
}

static void test_dialogue_rejections(void)
{
    test_section("dialogue semantic rejections (version, missing fields, unknown jumps, duplicates)");
    expect_dialogue_variant(MIN_DLG, "dialogue version 2", "\"version\":1", "\"version\":2", CSE_ERR_VERSION, "version");
    expect_dialogue_variant(MIN_DLG, "dialogue missing version", "\"version\":1,", "", CSE_ERR_VERSION, "version");
    expect_dialogue_bad("[]", CSE_ERR_FORMAT, "object", "dialogue root is an array");
    expect_dialogue_variant(MIN_DLG, "dialogue missing id", "\"id\":\"unit_talk\",", "", CSE_ERR_FORMAT, "'id'");
    expect_dialogue_variant(MIN_DLG, "dialogue missing start", "\"start\":\"a\",", "", CSE_ERR_FORMAT, "start");
    expect_dialogue_variant(MIN_DLG, "dialogue start missing node", "\"start\":\"a\"", "\"start\":\"zzz\"", CSE_ERR_FORMAT, "start");
    expect_dialogue_variant(MIN_DLG, "dialogue missing nodes", "," MIN_NODES, "", CSE_ERR_FORMAT, "nodes");
    expect_dialogue_variant(MIN_DLG, "dialogue empty nodes", MIN_NODES, "\"nodes\":[]", CSE_ERR_FORMAT, "nodes");
    expect_dialogue_variant(MIN_DLG, "dialogue nodes wrong type", MIN_NODES, "\"nodes\":{}", CSE_ERR_FORMAT, "nodes");
    expect_dialogue_variant(MIN_DLG, "dialogue nodes entry not object", MIN_NODES, "\"nodes\":[1]", CSE_ERR_FORMAT, "must be an object");
    expect_dialogue_variant(MIN_DLG, "dialogue missing speaker", "\"speaker\":\"乙\",", "", CSE_ERR_FORMAT, "speaker");
    expect_dialogue_variant(MIN_DLG, "dialogue missing text", "\"text\":\"第一句\",", "", CSE_ERR_FORMAT, "text");
    expect_dialogue_variant(MIN_DLG, "dialogue missing node id", "\"id\":\"b\",", "", CSE_ERR_FORMAT, "id");
    expect_dialogue_variant(MIN_DLG, "dialogue duplicate node id", "\"id\":\"b\"", "\"id\":\"a\"", CSE_ERR_FORMAT, "duplicate");
    expect_dialogue_variant(MIN_DLG, "dialogue unknown next", "\"next\":\"b\"", "\"next\":\"ghost\"", CSE_ERR_FORMAT, "unknown node");
    expect_dialogue_variant(MIN_DLG, "dialogue next wrong type", "\"next\":\"b\"", "\"next\":5", CSE_ERR_FORMAT, "node id or null");
    expect_dialogue_variant(MIN_DLG, "dialogue speaker too long", "\"speaker\":\"乙\"",
                            "\"speaker\":\"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789abcdef\"",
                            CSE_ERR_FORMAT, "speaker");

    expect_dialogue_variant(CHOICE_DLG, "dialogue unknown choice next", "\"next\":\"b\"", "\"next\":\"ghost\"", CSE_ERR_FORMAT,
                            "unknown node");
    expect_dialogue_variant(CHOICE_DLG, "dialogue choice missing text", "\"text\":\"去 b\",", "", CSE_ERR_FORMAT, "text");
    expect_dialogue_variant(CHOICE_DLG, "dialogue choice wrong type", CHOICE_LIST, "\"choices\":[1]", CSE_ERR_FORMAT,
                            "must be an object");
    expect_dialogue_variant(CHOICE_DLG, "dialogue choices wrong type", CHOICE_LIST, "\"choices\":{}", CSE_ERR_FORMAT, "choices");
    expect_dialogue_variant(CHOICE_DLG, "dialogue more than 3 choices", CHOICE_LIST,
                            "\"choices\":[{\"text\":\"1\",\"next\":\"b\"},{\"text\":\"2\",\"next\":\"b\"},"
                            "{\"text\":\"3\",\"next\":\"b\"},{\"text\":\"4\",\"next\":null}]",
                            CSE_ERR_FORMAT, "at most 3");
    expect_dialogue_variant(CHOICE_DLG, "dialogue choice next wrong type", "\"next\":\"b\"", "\"next\":7", CSE_ERR_FORMAT,
                            "node id or null");

    CseDialogue d;
    char err[256] = { 0 };
    CseJson *root = NULL;
    if (parse_root(MIN_DLG, &root, "dialogue null-argument setup")) {
        TEST_CHECK_INT(cse_dialogue_parse_json(NULL, &d, err, sizeof(err)), CSE_ERR_INVALID_ARG, "dialogue parse(root=NULL) -> INVALID_ARG");
        TEST_CHECK_INT(cse_dialogue_parse_json(root, NULL, err, sizeof(err)), CSE_ERR_INVALID_ARG, "dialogue parse(out=NULL) -> INVALID_ARG");
        cse_json_free(root);
    }
    TEST_CHECK_INT(cse_dialogue_load(NULL, &d, err, sizeof(err)), CSE_ERR_INVALID_ARG, "dialogue load(path=NULL) -> INVALID_ARG");
    TEST_CHECK_INT(cse_dialogue_load("resources/data/demo_dialogue.json", NULL, err, sizeof(err)), CSE_ERR_INVALID_ARG,
                   "dialogue load(out=NULL) -> INVALID_ARG");
    err[0] = '\0';
    TEST_CHECK_INT(cse_dialogue_load("resources/data/definitely_missing_dialogue.json", &d, err, sizeof(err)), CSE_ERR_IO,
                   "dialogue load(missing file) -> CSE_ERR_IO");
    TEST_CHECK(err[0] != '\0', "missing dialogue file reports an error");
}

static void test_real_scene(void)
{
    test_section("real resource: resources/data/demo_scene.json");
    CseSceneConfig s;
    memset(&s, 0x5A, sizeof(s));
    char err[256] = { 0 };
    const CseResult r = cse_scene_load("resources/data/demo_scene.json", &s, err, sizeof(err));
    TEST_CHECK(r == CSE_OK, "cse_scene_load(demo_scene.json) succeeds (got %s, %s)", cse_result_string(r), err);
    if (r != CSE_OK) return;

    TEST_CHECK_INT(s.version, 1, "scene version 1");
    TEST_CHECK_STR(s.id, "rift_observatory", "scene id is rift_observatory");
    TEST_CHECK_INT(s.actorCount, 12, "12 actors loaded");
    TEST_CHECK_INT(s.propCount, 7, "7 props loaded");
    TEST_CHECK_INT(s.telegraphCount, 4, "4 telegraphs loaded");

    TEST_CHECK(s.camera.yawDeg == 45.0f && s.camera.pitchDeg == 38.0f, "camera yaw=45 pitch=38");
    TEST_CHECK(s.camera.scale == 50.0f && s.camera.originX == 480.0f && s.camera.originY == 274.0f, "camera scale=50 origin=(480,274)");
    TEST_CHECK(s.camera.arenaRadius == 6.4f && s.camera.depthScale == 0.015625f, "camera arenaRadius=6.4 depthScale=0.015625");

    TEST_CHECK(s.palette.skyTop == 0x080B20u && s.palette.skyBottom == 0x251445u && s.palette.nebula == 0x6A3EB5u,
               "palette sky_top/sky_bottom/nebula");
    TEST_CHECK(s.palette.stoneDark == 0x252A58u && s.palette.stoneMid == 0x3C447Cu && s.palette.stoneLight == 0x5D699Fu,
               "palette stone_dark/stone_mid/stone_light");
    TEST_CHECK(s.palette.seam == 0x12152Eu && s.palette.rim == 0xA5B6E8u && s.palette.rune == 0x7DE8FFu && s.palette.runeGlow == 0x2BB9E8u,
               "palette seam/rim/rune/rune_glow");
    TEST_CHECK(s.palette.crack == 0x0B0D22u && s.palette.rockDark == 0x101229u && s.palette.rockLight == 0x3B376Au,
               "palette crack/rock_dark/rock_light");

    const CseActorDef *hero = &s.actors[0];
    TEST_CHECK_STR(hero->id, "hero_lan", "actor[0].id hero_lan");
    TEST_CHECK_STR(hero->archetype, "blade", "actor[0].archetype blade");
    TEST_CHECK_STR(hero->anim, "hero", "actor[0].anim hero");
    TEST_CHECK(hero->x == 2.97f && hero->z == 2.97f && hero->rotDeg == 0.0f, "hero at (2.97, 2.97) rotation 0");
    TEST_CHECK(hero->scale == 1.08f && hero->phase == 0.0f && hero->color == 0x36E4D2u, "hero scale 1.08 phase 0 colour #36E4D2");
    TEST_CHECK(hero->movable, "hero is movable");
    TEST_CHECK_STR(s.actors[1].id, "slime_tuanzi", "actor[1].id slime_tuanzi");
    TEST_CHECK_STR(s.actors[1].archetype, "slime", "actor[1].archetype slime");
    TEST_CHECK_STR(s.actors[1].anim, "loop_slime", "actor[1].anim loop_slime");
    TEST_CHECK(s.actors[1].x == 1.035f && s.actors[1].z == 3.864f && s.actors[1].rotDeg == -20.0f, "actor[1] position/rotation");
    TEST_CHECK(s.actors[1].scale == 0.92f && s.actors[1].phase == 0.2f && s.actors[1].color == 0x7DF4D1u, "actor[1] scale/phase/colour");
    TEST_CHECK(!s.actors[1].movable, "actor[1] is not movable");
    TEST_CHECK_STR(s.actors[11].id, "knight_chenxing", "actor[11].id knight_chenxing");
    TEST_CHECK_STR(s.actors[11].anim, "loop_guard", "actor[11].anim loop_guard");
    TEST_CHECK(s.actors[11].x == 3.985f && s.actors[11].z == -0.349f && s.actors[11].color == 0x73B9FFu, "actor[11] position/colour");

    int movableCount = 0, movableIndex = -1;
    bool actorsSane = true;
    for (int i = 0; i < s.actorCount; i++) {
        const CseActorDef *a = &s.actors[i];
        if (a->id[0] == '\0' || a->archetype[0] == '\0' || a->anim[0] == '\0') actorsSane = false;
        if (a->color == 0) actorsSane = false;
        if (a->scale < 0.3f || a->scale > 3.0f) actorsSane = false;
        if (a->x * a->x + a->z * a->z >= s.camera.arenaRadius * s.camera.arenaRadius) actorsSane = false;
        if (a->movable) { movableCount++; movableIndex = i; }
        for (int j = 0; j < i; j++) if (strcmp(a->id, s.actors[j].id) == 0) actorsSane = false;
    }
    TEST_CHECK(actorsSane, "all 12 actors have ids/archetypes/anims/colours, unique ids and lie inside the arena");
    TEST_CHECK(movableCount == 1 && movableIndex == 0, "exactly one movable actor (the hero at index 0)");

    TEST_CHECK_STR(s.props[0].kind, "crystal", "prop[0].kind crystal");
    TEST_CHECK(s.props[0].x == -5.0f && s.props[0].z == -1.8f && s.props[0].y == 1.25f && s.props[0].scale == 1.0f, "prop[0] position/scale");
    TEST_CHECK(s.props[0].rotDeg == 10.0f && s.props[0].phase == 0.0f && s.props[0].color == 0x5FE9FFu, "prop[0] rotation/phase/colour");
    TEST_CHECK_STR(s.props[4].kind, "crystal", "prop[4].kind crystal");
    TEST_CHECK(s.props[4].x == 0.2f && s.props[4].z == -5.2f && s.props[4].y == 1.65f && s.props[4].color == 0x7CF6FFu, "prop[4] position/colour");
    TEST_CHECK_STR(s.props[5].kind, "banner", "prop[5].kind banner");
    TEST_CHECK(s.props[5].x == -5.25f && s.props[5].z == 0.45f && s.props[5].y == 0.0f && s.props[5].scale == 1.05f, "prop[5] position/scale");
    TEST_CHECK(s.props[5].rotDeg == 12.0f && s.props[5].phase == 0.5f && s.props[5].color == 0x35D8EAu, "prop[5] rotation/phase/colour");
    TEST_CHECK_STR(s.props[6].kind, "banner", "prop[6].kind banner");
    TEST_CHECK(s.props[6].color == 0xFFB45Eu && s.props[6].rotDeg == -12.0f, "prop[6] colour/rotation");
    int crystalCount = 0, bannerCount = 0;
    for (int i = 0; i < s.propCount; i++) {
        if (strcmp(s.props[i].kind, "crystal") == 0) crystalCount++;
        else if (strcmp(s.props[i].kind, "banner") == 0) bannerCount++;
    }
    TEST_CHECK(crystalCount == 5 && bannerCount == 2, "props are 5 crystals + 2 banners");

    TEST_CHECK_STR(s.telegraphs[0].id, "danger_left", "telegraph[0].id danger_left");
    TEST_CHECK_STR(s.telegraphs[0].kind, "danger", "telegraph[0].kind danger");
    TEST_CHECK(s.telegraphs[0].x == -1.6f && s.telegraphs[0].z == 0.6f && s.telegraphs[0].radius == 1.35f, "telegraph[0] position/radius");
    TEST_CHECK(s.telegraphs[0].period == 2.8f && s.telegraphs[0].phase == 0.2f && s.telegraphs[0].color == 0xFF5A57u, "telegraph[0] period/phase/colour");
    TEST_CHECK_STR(s.telegraphs[1].id, "danger_right", "telegraph[1].id danger_right");
    TEST_CHECK(s.telegraphs[1].kind[0] == 'd' && s.telegraphs[1].color == 0xFFC857u && s.telegraphs[1].x == 2.2f && s.telegraphs[1].z == -0.4f,
               "telegraph[1] danger colour/position");
    TEST_CHECK_STR(s.telegraphs[2].id, "ally_ring", "telegraph[2].id ally_ring");
    TEST_CHECK_STR(s.telegraphs[2].kind, "ally", "telegraph[2].kind ally");
    TEST_CHECK(s.telegraphs[2].radius == 1.55f && s.telegraphs[2].period == 4.8f && s.telegraphs[2].color == 0x5DEBFFu, "telegraph[2] radius/period/colour");
    TEST_CHECK_STR(s.telegraphs[3].id, "danger_back", "telegraph[3].id danger_back");
    TEST_CHECK(s.telegraphs[3].x == -0.4f && s.telegraphs[3].z == -2.2f && s.telegraphs[3].radius == 1.10f && s.telegraphs[3].period == 3.0f &&
                   s.telegraphs[3].phase == 2.0f && s.telegraphs[3].color == 0xFF7B54u,
               "telegraph[3] position/radius/period/phase/colour");

    TEST_CHECK_INT(s.particles.count, 96, "particle count 96");
    TEST_CHECK(s.particles.colorA == 0x70F4FFu && s.particles.colorB == 0xFFD27Au && s.particles.speed == 1.0f && s.particles.seed == 1337u,
               "particle colours/speed/seed");

    TEST_CHECK_STR(s.ui.title, "破裂的世界", "ui title is 破裂的世界");
    TEST_CHECK_STR(s.ui.subtitle, "CSE 引擎 · 纯 CPU 技术演示", "ui subtitle");
    TEST_CHECK_STR(s.ui.badgeDesktop, "CPU 光栅 · RGB565 + D16 · SIMD", "ui badge_desktop");
    TEST_CHECK_STR(s.ui.badgeMobile, "GLES 2.0 · 触屏交互", "ui badge_mobile");
    TEST_CHECK_STR(s.ui.objectiveTitle, "技术演示 · 裂隙观测台", "ui objective_title");
    TEST_CHECK(strstr(s.ui.objectiveLine, "12 个 CPU 蒙皮角色") != NULL && strstr(s.ui.objectiveLine, "4 个地面预警区") != NULL,
               "ui objective_line mentions 12 skinned actors and 4 telegraph zones");
    TEST_CHECK(strstr(s.ui.hintDesktop, "WASD") != NULL && strstr(s.ui.hintDesktop, "F5") != NULL && strstr(s.ui.hintDesktop, "F9") != NULL,
               "ui hint_desktop mentions WASD / F5 / F9");
    TEST_CHECK(s.ui.hintMobile[0] != '\0', "ui hint_mobile is non-empty");
    TEST_CHECK_STR(s.ui.stageBadge, "TECH DEMO / 可交互", "ui stage_badge");
    TEST_CHECK_STR(s.ui.autoplayLabel, "自动演示", "ui autoplay_label");
    TEST_CHECK_STR(s.ui.interactiveLabel, "交互模式", "ui interactive_label");
    TEST_CHECK_STR(s.ui.readyMessage, "引擎已就绪 · 数据与字体已加载", "ui ready_message");
}

static void test_real_dialogue(void)
{
    test_section("real resource: resources/data/demo_dialogue.json");
    CseDialogue d;
    memset(&d, 0x5A, sizeof(d));
    char err[256] = { 0 };
    const CseResult r = cse_dialogue_load("resources/data/demo_dialogue.json", &d, err, sizeof(err));
    TEST_CHECK(r == CSE_OK, "cse_dialogue_load(demo_dialogue.json) succeeds (got %s, %s)", cse_result_string(r), err);
    if (r != CSE_OK) return;

    TEST_CHECK_INT(d.version, 1, "dialogue version 1");
    TEST_CHECK_STR(d.id, "observatory_intro", "dialogue id observatory_intro");
    TEST_CHECK_INT(d.start, 0, "start node is index 0");
    TEST_CHECK_INT(d.nodeCount, 6, "six dialogue nodes loaded");
    const char *ids[6] = { "intro", "howto", "engine", "data", "limits", "end" };
    const char *speakers[6] = { "观测员 · 岚", "观测员 · 岚", "引擎记录", "数据驱动", "边界说明", "观测员 · 岚" };
    bool idsOk = true, speakersOk = true, textOk = true, findOk = true;
    for (int i = 0; i < 6; i++) {
        if (strcmp(d.nodes[i].id, ids[i]) != 0) idsOk = false;
        if (strcmp(d.nodes[i].speaker, speakers[i]) != 0) speakersOk = false;
        if (d.nodes[i].text[0] == '\0') textOk = false;
        if (cse_dialogue_find_node(&d, ids[i]) != i) findOk = false;
    }
    TEST_CHECK(idsOk, "node ids are intro/howto/engine/data/limits/end in order");
    TEST_CHECK(speakersOk, "speaker names match the JSON (including Chinese and middle dots)");
    TEST_CHECK(textOk, "every node has non-empty text");
    TEST_CHECK(findOk, "cse_dialogue_find_node resolves all six ids to their indices");
    TEST_CHECK_INT(cse_dialogue_find_node(&d, "not_a_node"), -1, "unknown dialogue id resolves to -1");

    TEST_CHECK_INT(d.nodes[0].next, 1, "intro -> howto (1)");
    TEST_CHECK_INT(d.nodes[0].choiceCount, 0, "intro has no choices");
    TEST_CHECK(strstr(d.nodes[0].text, "欢迎来到裂隙观测台") != NULL && strstr(d.nodes[0].text, "CSE 引擎的技术演示") != NULL,
               "intro text contains the expected Chinese sentences");
    TEST_CHECK(strchr(d.nodes[0].text, '\n') != NULL, "intro text keeps its embedded newline from \\n");
    TEST_CHECK_INT(d.nodes[1].choiceCount, 2, "howto is the branch node with 2 choices");
    TEST_CHECK_STR(d.nodes[1].choices[0].text, "看看引擎做了什么", "howto choice 0 text");
    TEST_CHECK_STR(d.nodes[1].choices[1].text, "回到演示", "howto choice 1 text");
    TEST_CHECK_INT(d.nodes[1].choices[0].next, 2, "howto choice 0 -> engine (2)");
    TEST_CHECK_INT(d.nodes[1].choices[1].next, 5, "howto choice 1 -> end (5)");
    TEST_CHECK_INT(d.nodes[2].next, 3, "engine -> data (3)");
    TEST_CHECK_INT(d.nodes[3].next, 4, "data -> limits (4)");
    TEST_CHECK_INT(d.nodes[4].next, 5, "limits -> end (5)");
    TEST_CHECK_INT(d.nodes[5].next, -1, "end node has next=null -> -1");
    TEST_CHECK_INT(d.nodes[5].choiceCount, 0, "end node has no choices");
    TEST_CHECK(strstr(d.nodes[1].text, "移动角色") != NULL && strstr(d.nodes[1].text, "预警区") != NULL, "howto text contains the expected prompt");
    TEST_CHECK(strstr(d.nodes[2].text, "RGB565 + D16") != NULL && strstr(d.nodes[2].text, "GLES") != NULL, "engine text explains the CPU raster + GLES split");
    TEST_CHECK(strstr(d.nodes[5].text, "重新开始") != NULL, "end text mentions restarting the guide");

    int choiceNodes = 0;
    for (int i = 0; i < d.nodeCount; i++) {
        if (d.nodes[i].choiceCount > 0) choiceNodes++;
        for (int c = 0; c < d.nodes[i].choiceCount; c++) {
            if (d.nodes[i].choices[c].next < -1 || d.nodes[i].choices[c].next >= d.nodeCount) TEST_CHECK(0, "choice target out of range at node %d choice %d", i, c);
            if (d.nodes[i].choices[c].text[0] == '\0') TEST_CHECK(0, "empty choice text at node %d choice %d", i, c);
        }
        if (d.nodes[i].choiceCount == 0 && (d.nodes[i].next < -1 || d.nodes[i].next >= d.nodeCount)) {
            TEST_CHECK(0, "next target out of range at node %d", i);
        }
    }
    TEST_CHECK_INT(choiceNodes, 1, "exactly one branch node");
}

int main(void)
{
    if (test_env_init() != 0) return 2;
    test_begin("cse_test_data");
    test_minimal_positive();
    test_scene_rejections();
    test_dialogue_rejections();
    test_real_scene();
    test_real_dialogue();
    return test_summary();
}
