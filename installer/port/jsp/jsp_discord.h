// ENHANCEMENT (Discord status): what the game shows on the player's Discord profile (jsp_discord.cpp). Off unless JSP_DISCORD_APP_ID is
// set (or JSP_DISCORD_LOG=1, which only writes the status to the log); JSP_DISCORD=0 turns both off. The pure parts (the texts) are in
// jsp_discord_state.h.
#pragma once
#include <cstdint>

// What is on screen. jsp_game.cpp takes it on the game's own thread, read only; the status thread copies it.
struct JspPresenceRaw {
    int title = 0;          // startup, before the main menu was ever up: logos, tips and the title screen
    int main_list = 0;      // the main menu's list is up
    int menu = 0;           // any menu scene (no fight HUD, scene below the loading steps)
    int charsel = 0;        // character select is up
    int stagesel = 0;       // stage select is up
    int fight = 0;          // the fight HUD was drawn in the last half second
    int paused = 0;         // the game's pause menu is up (the HUD is gone then)
    int training = 0;       // the Training menu row was taken (g_training_mode)
    int stage = -1;         // stage select's value (+0x6C) when it was last up, forgotten at the main menu; -1 = not seen
    // The fight's own battle units, read only while the fight HUD is up: world W = *(*(TOC-0x7A90)), per team a list of 4 unit indices at
    // W+0x34+team*0x18 (-1 none), unit records at W+0x60+0x94*index: +0x00 halfword character, +0x08 role (1 leader, 2 partner, 3 Support),
    // +0x0C team. Only units whose team word matches their list are kept. (The menus' setup records are not used: online they stay empty.)
    int units = 0;
    int u_chr[6] = {0}, u_team[6] = {0}, u_role[6] = {0};
    int menu_row = -1;      // the main menu's cursor 0x00956550: stays on the entry that was opened (0 J-Adventure, 3 Free Battle)
    int ko[2] = {-1, -1};   // KOs scored by red / blue, when the game code already found the KO counters; -1 unknown
};

extern "C" void jsp_game_presence_on(void);                 // jsp_game.cpp: start taking the picture above
extern "C" void jsp_game_presence(JspPresenceRaw* out);     // jsp_game.cpp: the last picture, any thread
extern "C" void jsp_discord_start(void);                    // main.cpp: starts the status thread when the settings ask for it
