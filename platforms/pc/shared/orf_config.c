/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The Config.ini rFactor.exe writes when it starts and cannot open one (orf_config.h; spec_pc_video 1.9). At its start
   (sub_495250, called by WinMain before anything else, and again at each mod's load) the game opens Config.ini in its
   folder; when it cannot, it writes one with the values it holds, its defaults (sub_4941E0, the defaults of the
   configuration's constructor sub_493780), opens it again and reads it, and never writes it again. It reads no
   registry key and no system language for it: its dictionary is GAME.DIC of Support\Languages, which no installation
   holds, so such a game is in English. Written from the spec's prose; the landmarks only name where it was read. */
#include "orf_config.h"

#include <string.h>

/* The lines in the order the game writes them, its file layer's header first (a text file it writes: the header of
   spec_replay 8.1, mode letter "a", its three words 0, as the player file's first line). */
static const char *const k_lines[] = {
    "//[[gMa1.002f (c)2007    ]] [[            ]]",
    "[COMPONENTS]",
    "GamesDir=RFM\\",
    "SoundDir=GameData\\Sounds\\",
    "VehicleSound=GameData\\Sounds\\",
    "OptionsAnim=UIData\\Movies\\",
    "OptionsFlags=GameData\\Nations\\",
    "OptionsSounds=UIData\\UISounds\\",
    "OSCFile=ui.osc",
    "OptionsDir=UIData\\",
    "ReplayDir=ReplayFridge\\Replays\\",
    "ReplayPluginsDir=ReplayFridge\\Plugins\\",
    "PluginsDir=Plugins\\",
    "MovieDir=MovieFiles\\",
    "TracksDir=GameData\\Locations\\",
    "PitsDir=GameData\\Scripts\\",
    "VehiclesDir=GameData\\Vehicles\\",
    "DriversDir=GameData\\Talent\\",
    "HelmetsDir=GameData\\Helmets\\",
    "CommentaryDir=GameData\\Commentary\\",
    "CommentaryFile=CommentaryEnglish-USA.ini",
    "LogDir=UserData\\Log\\",
    "SaveDir=UserData\\",
    "MusicDir=Music\\",
    "CameraEditorResourceDir=DevFiles\\CamEd\\",
    "ShadersDir=GameData\\Shared\\",
    "ControllerDir=UserData\\Controller\\",
    "ScreenShotsDir=UserData\\ScreenShots\\",
    "SupportDir=Support\\",
    /* without its final backslash, as the constructor holds it (the reader adds one to a folder it reads) */
    "LanguagesDir=Support\\Languages",
    "LanguagesFile=GAME.DIC",
    "CPURating=1",
    "SystemRAM=0",
    "VideoRAM=0",
    "ObjDetail=1",
    "TexDetail=1",
    /* empty: the game's video then starts rF Config (spec_pc_video 2.2); rfpc and the launcher choose the screen */
    "VideoGUID=",
    "VideoDriver=0",
    "VideoMode=0",
    "VideoRefresh=0",
    "WindowedMode=0",
    "RunBenchmarks=1",
    "FSAA=0",
    "VSync=0",
    "ShaderLevel=0",
    "SubViews=0",
    "WidescreenUI=1",
    "MinimumVidRes=(800, 600)",
    "MaximumVidRes=(8000, 6000)",
    "",
    "[INSTALL]",
    "InstallFrom=",
    "InstallTo=",
    "",
    "[AUTOLAUNCH]",
    /* the automatic launch's mode (0, "Off") and its time (600 seconds), as its object starts */
    "Mode=Off",
    "LaunchTime=600",
    "",
    "[VERSION]",
    /* the game's version, 1.255 in "%f" (the C library's locale: a point) and a "g"; no line end after it */
    "Version=1.255000g",
};

size_t orf_config_default(char *out, size_t cap) {
    size_t at = 0, i, n = sizeof(k_lines) / sizeof(k_lines[0]);
    if (!cap) return 0;
    for (i = 0; i < n; i++) {
        size_t l = strlen(k_lines[i]);
        const char *end = i + 1 < n ? "\r\n" : "";
        size_t e = strlen(end);
        if (at + l + e >= cap) break;
        memcpy(out + at, k_lines[i], l);
        at += l;
        memcpy(out + at, end, e);
        at += e;
    }
    out[at] = 0;
    return at;
}
