#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "libaseq_internal.h"

void lj_set_error(libaseq *la, const char *fmt, ...) {
    va_list args;
    if (la == NULL) {
        return;
    }
    va_start(args, fmt);
    vsnprintf(la->error, sizeof(la->error), fmt, args);
    va_end(args);
}

const char *lj_version_name(void) {
#if defined(VERSION_US)
    return "VERSION_US";
#elif defined(VERSION_EU)
    return "VERSION_EU";
#elif defined(VERSION_JP)
    return "VERSION_JP";
#elif defined(VERSION_SH)
    return "VERSION_SH";
#elif defined(VERSION_CN)
    return "VERSION_CN";
#else
    return "VERSION_US";
#endif
}

char *lj_strdup(const char *s) {
    size_t len;
    char *copy;
    if (s == NULL) {
        return NULL;
    }
    len = strlen(s) + 1;
    copy = (char *) malloc(len);
    if (copy != NULL) {
        memcpy(copy, s, len);
    }
    return copy;
}

int lj_file_exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        return 0;
    }
    fclose(f);
    return 1;
}

int lj_read_file(const char *path, char **out_data, size_t *out_size) {
    FILE *f;
    long size;
    char *data;
    size_t got;

    *out_data = NULL;
    *out_size = 0;

    f = fopen(path, "rb");
    if (f == NULL) {
        return -1;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return -1;
    }
    size = ftell(f);
    if (size < 0) {
        fclose(f);
        return -1;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return -1;
    }
    data = (char *) malloc((size_t) size + 1);
    if (data == NULL) {
        fclose(f);
        return -1;
    }
    got = fread(data, 1, (size_t) size, f);
    fclose(f);
    if (got != (size_t) size) {
        free(data);
        return -1;
    }
    data[size] = '\0';
    *out_data = data;
    *out_size = (size_t) size;
    return 0;
}

/*
 * Remove C/C++ comments without touching strings.  The JSON bank files use
 * comments, but tools/json.h implements strict JSON.
 */
char *lj_strip_comments(const char *text) {
    size_t len = strlen(text);
    char *out = (char *) malloc(len + 1);
    size_t i = 0;
    size_t j = 0;
    int in_string = 0;
    int escaped = 0;

    if (out == NULL) {
        return NULL;
    }

    while (i < len) {
        char c = text[i];
        if (in_string) {
            out[j++] = c;
            if (escaped) {
                escaped = 0;
            } else if (c == '\\') {
                escaped = 1;
            } else if (c == '"') {
                in_string = 0;
            }
            i++;
            continue;
        }

        if (c == '"') {
            in_string = 1;
            out[j++] = c;
            i++;
        } else if (c == '/' && i + 1 < len && text[i + 1] == '/') {
            i += 2;
            while (i < len && text[i] != '\n') {
                i++;
            }
        } else if (c == '/' && i + 1 < len && text[i + 1] == '*') {
            i += 2;
            while (i + 1 < len && !(text[i] == '*' && text[i + 1] == '/')) {
                i++;
            }
            if (i + 1 < len) {
                i += 2;
            }
        } else {
            out[j++] = c;
            i++;
        }
    }
    out[j] = '\0';
    return out;
}

const char *lj_json_string(const json_value *value) {
    const char *data;
    size_t len;
    if (value == NULL || json_type_get(value) != JSON_STRING) {
        return NULL;
    }
    if (json_string_get(value, &data, &len) != JSON_OK) {
        return NULL;
    }
    return data;
}

const json_value *lj_object_get(const json_value *object, const char *key) {
    if (object == NULL || json_type_get(object) != JSON_OBJECT) {
        return NULL;
    }
    return json_object_get(object, key);
}

const json_value *lj_array_get(const json_value *array, size_t index) {
    if (array == NULL || json_type_get(array) != JSON_ARRAY) {
        return NULL;
    }
    return json_array_get(array, index);
}

size_t lj_array_size(const json_value *array) {
    if (array == NULL || json_type_get(array) != JSON_ARRAY) {
        return 0;
    }
    return json_array_size(array);
}

int lj_number_double(const json_value *value, double *out) {
    if (value == NULL || json_type_get(value) != JSON_NUMBER) {
        return 0;
    }
    return json_number_get_double(value, out) == JSON_OK;
}

int lj_number_long(const json_value *value, long *out) {
    double d;
    if (value == NULL || json_type_get(value) != JSON_NUMBER) {
        return 0;
    }
    if (json_number_get_long(value, out) == JSON_OK) {
        return 1;
    }
    if (json_number_get_double(value, &d) == JSON_OK) {
        *out = (long) d;
        return 1;
    }
    return 0;
}

int lj_member_present(const json_value *object, const char *key) {
    return lj_object_get(object, key) != NULL;
}

int lj_ifdef_matches(const json_value *array) {
    size_t i;
    const char *name;
    const char *version = lj_version_name();

    if (array == NULL || json_type_get(array) != JSON_ARRAY) {
        return 0;
    }
    for (i = 0; i < lj_array_size(array); i++) {
        name = lj_json_string(lj_array_get(array, i));
        if (name != NULL && strcmp(name, version) == 0) {
            return 1;
        }
    }
    return 0;
}

/*
 * Resolve {"ifdef": [...], "then": ..., "else": ...} recursively at the top
 * level.  Instrument-level "ifdef" keys are handled separately by callers.
 */
const json_value *lj_resolve_if(const json_value *value) {
    const json_value *ifdef;
    const json_value *then_value;
    const json_value *else_value;

    while (value != NULL && json_type_get(value) == JSON_OBJECT) {
        ifdef = json_object_get(value, "ifdef");
        then_value = json_object_get(value, "then");
        else_value = json_object_get(value, "else");
        if (ifdef == NULL || then_value == NULL || else_value == NULL) {
            break;
        }
        value = lj_ifdef_matches(ifdef) ? then_value : else_value;
    }
    return value;
}

int lj_parse_json_file(const char *path, json_root *out, json_error *err) {
    char *raw = NULL;
    char *stripped;
    size_t size = 0;
    json_status status;

    if (lj_read_file(path, &raw, &size) != 0) {
        return -1;
    }
    stripped = lj_strip_comments(raw);
    free(raw);
    if (stripped == NULL) {
        return -1;
    }
    status = json_parse(stripped, out, err);
    free(stripped);
    if (status != JSON_OK) {
        return -2;
    }
    return 0;
}
