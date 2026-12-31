#pragma once
#include <stdint.h>
int sceSystemServiceLoadExec(const char* path, const char* const* args);
int32_t sceSystemServiceParamGetInt(int32_t paramId, int32_t* value);
