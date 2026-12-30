#pragma once
#include <stddef.h>
enum { ORBIS_USER_SERVICE_USER_ID_INVALID = -1, ORBIS_KERNEL_PRIO_FIFO_LOWEST = 767 };
struct OrbisUserServiceInitializeParams { int priority; };
struct OrbisUserServiceLoginUserIdList { int userId[4]; };
int sceUserServiceInitialize(OrbisUserServiceInitializeParams* params);
int sceUserServiceGetInitialUser(int* user);
int sceUserServiceGetUserName(int user, char* name, size_t size);
int sceUserServiceGetLoginUserIdList(OrbisUserServiceLoginUserIdList* list);
