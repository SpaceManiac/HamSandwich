#ifndef GUY_H
#define GUY_H

#include <memory>
#include "map.h"
#include "monster.h"
#include "jamulspr.h"
#include "display.h"

#define ACTION_IDLE	0
#define ACTION_BUSY 1

class Guy final
{
	public:
		Guy(void);
		~Guy(void);

		void Update(Map *map,world_t *world);
		void EditorUpdate(Map *map);
		void Render(byte light);
		byte CanWalk(int xx,int yy,Map *map,world_t *world);
		void NextFrame(void);
		void SeqFinished(void);
		void MonsterControl(Map *map,world_t *world);
		byte CoconutBonk(int xx,int yy,Guy *him);
		byte AttackCheck(byte size,int xx,int yy,Guy *him);
		void AttackThem(void);
		void GetShot(int dx,int dy,byte damage,Map *map,world_t *world, bool bypassInvincible=false);
		void CalculateRect(void);
		byte IsAwake(void);

		int x,y,z;
		int oldx,oldy;
		int dx,dy,dz;
		byte mapx,mapy;
		byte lastBumpX,lastBumpY;
		byte facing;

		int mind;		// brain variables for AI
		byte mind1;
		byte mind2;
		byte mind3;

		byte reload;
		byte poison;

		byte ouch;
		byte action;
		word frmTimer;
		word frmAdvance;
		byte frm;
		byte seq;
		char bright;
		byte friendly;

		
		byte placed;	// if this monster was placed on the overworld, this is 1- makes it immobile
		
		word mindControl;
		Guy *target;
		Guy *parent;
		int hp,maxHP;
		int type;
		int rectx,recty,rectx2,recty2;	// for collision checks
		word ID;	// just a copy of the guy's number
		byte item;	// what item you're carrying
		byte frozen;
		word ignited;

		int aiType;
		byte fromColor,toColor;
		char brtChange;
		char name[32];

		std::unique_ptr<sprite_set_t> customSpr; // custom sprites
};

extern Guy *goodguy;

void InitGuys(int max);
void ExitGuys(void);
void UpdateGuys(Map *map,world_t *world);
void EditorUpdateGuys(Map *map);
void RenderGuys(byte light);
Guy *AddGuy(int x,int y,int z,int type,byte friendly);
Guy *AddBaby(int x,int y,int z,int type,Guy *me);
Guy *GetGuy(word w);
void DeleteGuy(int x,int y,int type);
void AddMapGuys(Map *map);
Guy *FindVictim(int x,int y,byte size,int dx,int dy,byte damage,Map *map,world_t *world,byte friendly);
Guy *FindVictims(int x,int y,byte size,int dx,int dy,byte damage,Map *map,world_t *world,byte friendly);
Guy *FindVictims2(int x,int y,byte size,int dx,int dy,byte damage,Map *map,world_t *world,byte friendly);
word LockOnEvil(int x,int y);
word LockOnEvil2(int x,int y);
word LockOnGood(int x,int y);
word LockOnGood2(int x,int y);
byte GetGuyPos(word guy,int *x,int *y);
byte MonsterExists(int type);
void HealGoodguy(byte amt);
byte MossCheck(int x,int y);
void KillKids(Guy *g);
byte RaftNearby(void);
void GuySwap(int sx,int sy,int width,int height,int dx,int dy);
void ShiftGuys(char dx,char dy,Map *map);
void AddPygmy(Map *map,world_t *world,byte friendly);
void AddNinja(Map *map,world_t *world,byte friendly);
byte ControlMind(Guy *me);
void KillMonster(int x,int y,int type,byte nofx);
void MonsterLife(byte fx,int x,int y,int type,int newLife);
void MonsterMaxLife(byte fx,int x,int y,int type,int newLife);
byte CheckMonsterLife(int x,int y,int type,int life,byte flags);
byte SwapMe(int x,int y,byte size,Map *map);
int CountMonsters(int type);
int CountMonstersInRect(int type,int x,int y,int x2,int y2);
Guy *GetGuyOfType(int type);
Guy *GetChildren(Guy *g);
void RemoveGuy(Guy *g);
void Telefrag(Guy *g, bool sphinxException = false);
byte FreezeGuy(Guy *me);
byte TryToPushItem(int x,int y,int destx,int desty,Map *map,world_t *world);
void ChangeMonster(byte fx,int x,int y,int type,int newtype);
void ChangeMonsterAI(byte fx,int x,int y,int type,int newtype);
void ChangeTeam(byte fx,int x,int y,int type,byte team);
void ChangeMonsItem(byte fx,int x,int y,int type,int newItem);
byte CheckMonsterAwake(int x,int y,int type,byte flags);
Guy *FindMonster(int x,int y,int type);
byte BadguyRegions(int x,int y,int x2,int y2,int tx,int ty);
void MonsterLifeAmt(byte fx,int x,int y,int type,int amt);
void SetMonsterName(byte fx,int x,int y,int type,char *name);
void SetMonsterGraphics(byte fx,int x,int y,int type,char *name);
void SetMonsterColor(byte fx,int x,int y,int type,int colCode);
void SetMonsterBright(byte fx,int x,int y,int type,int bright);
byte CheckMonsterColor(int x,int y,int type,byte color);
Guy *GetGuyOfAIType(int type);
bool AddMonsterOffscreen(Map *map,world_t *world,int type,byte friendly);
int CountChildren(Guy *g);
void LaunchJunk(Map *map,Guy *me);
void Sneeze(void);
void Shock(Map *map,world_t *world,int type,int x,int y,byte liteup);


byte PeepAtGuy(int x,int y,Map *map,byte face);
void SuckIn(int x,int y,byte friendly);
void SpreadCharge(Guy *me);
byte ArrangeBats(byte facing, Guy *g);
void RaiseSkellies(void);
byte DyingSkellies(void);
byte Walkable(Guy *me,int x,int y,Map *map,world_t *world);
byte AttackCheck2(int xx,int yy,int xx2,int yy2,Guy *him);

void FindMonsterBrain(int myx,int myy);
void FindMonsterCandle(int myx,int myy);
#endif
