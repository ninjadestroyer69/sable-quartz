/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Android/SDL3 startup adapter for Open-rFactor (MFactor).
 *
 * SDL3 Android (SDLActivity.nativeRunMain) loads the engine shared library and
 * calls a function with signature: int func(int argc, char *argv[]).
 * The upstream engine entrypoint is: int main(void).
 *
 * This adapter provides the SDL-compatible symbol without modifying the
 * original engine main() or PC behavior.
 */
#include <android/log.h>

#define MF_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "MFactor", __VA_ARGS__)
#define MF_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "MFactor", __VA_ARGS__)

/* Engine entrypoint (game/main.c). Keep declaration isolated from SDL_main
 * macro renames. */
int main(void);

/*
 * SDL3 Android invokes this symbol (configured by MFactorActivity.getMainFunction()).
 * Keep signature exactly as SDL3 Android expects: int (*)(int,char**).
 */
int SDL_main(int argc, char *argv[])
{
    (void)argc;
    (void)argv;
    MF_LOGI("SDL_main adapter: launching Open-rFactor engine main()");
    /* Call existing engine main(). Return code is propagated to SDL/Java. */
    int rc = main();
    MF_LOGI("SDL_main adapter: engine main() returned %d", rc);
    return rc;
}
