#ifndef __GAME_LIST_H__
#define __GAME_LIST_H__

struct GameInfo
{
	const char *Name;
	const char *Switch;
	int			Enum;
};

extern const GameInfo GListOfGames[];


const char *GetEngineName(int Game);
void PrintGameList(bool tags = false);

int FindGameTag(const char *name);
// Reverse operation for FindGameTag()
const char* GetGameTag(int gameEnum);
// Human-readable display name for a game/engine enum ("Not detected" for GAME_UNKNOWN).
const char* GetGameDisplayName(int gameEnum);


#endif // __GAME_LIST_H__
