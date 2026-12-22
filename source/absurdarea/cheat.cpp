#include "cheat.h"
#include <ctype.h>
#include "quest.h"
#include "options.h"
#include "title.h"
#include "shop.h"
#include "map.h"
#include "game.h"
#include "string_extras.h"
#include "leveldef.h"
#include "music.h"

static const char cheatCode[][16] = {
	"controls",		  // reset this character's controls to the
	"goodbye",		  // deal 9999 damage to the player
	"idemandarefund", // refund all skill points
	"tellmemore",     // force enable commentary
};

static char lastKeys[17];	// the last 16 letter keys pressed

void InitCheater(void)
{
	int i;

	for(i=0;i<16;i++)
		lastKeys[i]='\0';

	lastKeys[16]='\0';	// a padding 0, so strcmp can be used
}

void CheatKey(char c)
{
	// scoot the existing letters over 1
	for (int i = 0; i < 15; i++)
		lastKeys[i]=lastKeys[i+1];
	// and stick the new one on the end
	lastKeys[15]=tolower(c);

	for (size_t i = 0; i < std::size(cheatCode); i++)
	{
		if(!strcmp(cheatCode[i],&lastKeys[16-strlen(cheatCode[i])]))
		{
			// cheat was triggered
			DoCheat(i);
			lastKeys[15]='\0';	// scrap the highest letter, effectively clearing the buffer
		}
	}
}

void DoCheat(byte w)
{
	switch(w)
	{
		case 0:	// controls
			memcpy(&player.var[VAR_CONTROLS],opt.control,sizeof(byte)*2*8);
			memcpy(&player.var[VAR_CONTROLS+2*8],opt.joyCtrl,sizeof(byte)*4);	// copy in the controls
			ApplyControlSettingsMem(&player.var[VAR_CONTROLS]);
			break;
		case 1:	// goodbye
			goodguy->hp = 1;
			meleeAttacker=NULL;
			goodguy->GetShotReal(0,0,1,curMap,&curWorld);	// AA fix for no talent XP
			break;
		case 2:	// idemandarefund
		{
			byte previous = player.skillPts;
			for (int i = 0; i < PLAYER_SKILLS; ++i)
			{
				if (255 - player.skillPts < player.skillLvl[i])
				{
					// skillPts maxed out
					continue;
				}
				player.skillPts += player.skillLvl[i];
				player.skillLvl[i] = 0;
			}
			char message[LOG_LEN];
			ham_sprintf(message, "Refunded %d skill points!", player.skillPts - previous);
			NewMessage(message, 0);
			break;
		}
		case 3: // tellmemore
			opt.modifier[29] = true;
			player.var[VAR_COMMENTARY] = !player.var[VAR_COMMENTARY];
			StopSong();
			Song(levelDef[player.levelNum].song);
			break;
	}
}
