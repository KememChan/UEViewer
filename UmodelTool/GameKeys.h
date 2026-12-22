#ifndef __GAME_KEYS_H__
#define __GAME_KEYS_H__

#include "Core.h"

#if UNREAL4
bool LoadAesKeysFromJson(const char* filename, FString* OutPrimaryKey = NULL, int* OutKeyCount = NULL, int* OutDynamicCount = NULL);
bool LoadAesKeysFromJsonText(const char* buffer, const char* sourceName, FString* OutPrimaryKey = NULL, int* OutKeyCount = NULL, int* OutDynamicCount = NULL);
bool FetchAndLoadGameAesKeys(int GameId, const char* Source, FString& OutStatus, const char* GamePath = NULL);
void GetGameKeyCachePath(int GameId, char* OutBuf, int BufSize, const char* GamePath = NULL);
#endif

#endif // __GAME_KEYS_H__
