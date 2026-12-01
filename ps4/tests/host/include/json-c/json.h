#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct json_object json_object;

typedef enum json_type
{
    json_type_null = 0,
    json_type_boolean,
    json_type_double,
    json_type_int,
    json_type_object,
    json_type_array,
    json_type_string,
} json_type;

json_object *json_tokener_parse(const char *text);
int json_object_object_get_ex(const json_object *object, const char *key,
                              json_object **value);
enum json_type json_object_get_type(const json_object *object);
const char *json_object_get_string(json_object *object);
int json_object_put(json_object *object);

#ifdef __cplusplus
}
#endif
