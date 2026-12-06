package com.mfactor.openrfactor;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.util.Log;

import org.libsdl.app.SDLActivity;

/**
 * MFactor - Android launcher activity.
 * Powered by the Open-rFactor engine (independent project).
 *
 * This class wires SDL3 Android startup to the native Open-rFactor engine library.
 * Native engine entrypoint: main() (exported by libOpen-rFactor.so).
 */
public class MFactorActivity extends SDLActivity {
    private static final String TAG = "MFactor";
    private static final int REQ_PICK_GAME_DATA = 1001;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        Log.i(TAG, "MFactor onCreate (powered by Open-rFactor engine)");
        super.onCreate(savedInstanceState);
        // Game-data selection is user-driven; do not auto-copy/modify assets.
        // A real SAF picker can be launched from UI/menu in a future task.
    }

    @Override
    protected String[] getLibraries() {
        // Order matters: SDL3 first, then engine library.
        return new String[] {
            "SDL3",
            "Open-rFactor"
        };
    }

    @Override
    protected String getMainFunction() {
        // Android adapter symbol provided by platforms/android/src/platform/android_entry.c
        // Signature: int SDL_main(int argc, char *argv[]) -> calls engine main(void).
        return "SDL_main";
    }

    @Override
    protected String[] getArguments() {
        return new String[0];
    }

    /** Optional: launch SAF folder picker for user-selected game data. */
    public void requestGameDataFolder() {
        try {
            Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
            intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
            intent.addFlags(Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
            startActivityForResult(intent, REQ_PICK_GAME_DATA);
        } catch (Exception e) {
            Log.e(TAG, "Failed to open folder picker", e);
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQ_PICK_GAME_DATA && resultCode == Activity.RESULT_OK && data != null) {
            Uri uri = data.getData();
            if (uri != null) {
                try {
                    final int takeFlags = data.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION;
                    getContentResolver().takePersistableUriPermission(uri, takeFlags);
                } catch (Exception e) {
                    Log.w(TAG, "Persistable URI permission not granted", e);
                }
                Log.i(TAG, "Game data folder selected: " + uri.toString());
                // TODO: pass selected URI/path to engine config once Android storage bridge exists.
            }
        }
    }
}
