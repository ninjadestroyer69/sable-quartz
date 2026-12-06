package com.mfactor.openrfactor;

import android.app.Activity;
import android.content.Intent;
import android.content.SharedPreferences;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.DocumentsContract;
import android.provider.Settings;
import android.util.Log;

import org.libsdl.app.SDLActivity;

import java.io.File;
import java.io.FileOutputStream;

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
    private static final int REQ_ALL_FILES_ACCESS = 1002;
    private static final String PREFS_GAME_ROOT = "pref_game_root";
    private static final String GAME_ROOT_FILE = "game_root_path";

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        Log.i(TAG, "MFactor onCreate (powered by Open-rFactor engine)");
        super.onCreate(savedInstanceState);

        // TASK033: the native engine needs POSIX access to the user's rFactor folder.
        // Ask for "All files access" (MANAGE_EXTERNAL_STORAGE) when it is missing.
        if (Build.VERSION.SDK_INT >= 30 && !Environment.isExternalStorageManager()) {
            try {
                Intent i = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                        Uri.parse("package:" + getPackageName()));
                startActivityForResult(i, REQ_ALL_FILES_ACCESS);
                Log.i(TAG, "Requested All files access (MANAGE_EXTERNAL_STORAGE)");
            } catch (Exception e) {
                Log.e(TAG, "Failed to open All files access settings", e);
            }
        }

        // Publish the saved game root (if any) for the native side.
        SharedPreferences prefs = getSharedPreferences(PREFS_GAME_ROOT, Activity.MODE_PRIVATE);
        String savedRoot = prefs.getString("selected_root", null);
        if (savedRoot != null) {
            writeGameRootForNative(savedRoot);
            Log.i(TAG, "Restored game root for native side: " + savedRoot);
        } else {
            Log.i(TAG, "No saved game root yet; native side will use its default");
        }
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

    /** Write the selected game root to app-private storage for the native engine. */
    private void writeGameRootForNative(String path) {
        try {
            File f = new File(getFilesDir(), GAME_ROOT_FILE);
            FileOutputStream fos = new FileOutputStream(f);
            fos.write(path.getBytes("UTF-8"));
            fos.close();
            Log.i(TAG, "Wrote native game root file: " + f.getAbsolutePath() + " = " + path);
        } catch (Exception e) {
            Log.e(TAG, "Failed to write game root file", e);
        }
    }

    /** Convert a SAF tree URI for primary/external storage into a real POSIX path. */
    private static String treeUriToPath(Uri treeUri) {
        if (treeUri == null) return null;
        if (!"content".equals(treeUri.getScheme())) return null;
        if (!"com.android.externalstorage.documents".equals(treeUri.getAuthority())) return null;
        try {
            String docId = DocumentsContract.getTreeDocumentId(treeUri); // e.g. "primary:Download/rFactor"
            String[] parts = docId.split(":");
            String volume = parts[0];
            String rel = parts.length > 1 ? parts[1] : "";
            String base;
            if ("primary".equalsIgnoreCase(volume) || volume.isEmpty()) {
                base = Environment.getExternalStorageDirectory().getAbsolutePath(); // /storage/emulated/0
            } else {
                base = "/storage/" + volume;
            }
            String path = rel.isEmpty() ? base : base + "/" + rel;
            Log.i(TAG, "SAF tree URI " + treeUri + " -> POSIX path " + path);
            return path;
        } catch (Exception e) {
            Log.e(TAG, "Failed to convert tree URI to path", e);
            return null;
        }
    }

    /** Launch SAF folder picker for user-selected game data. */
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

        if (requestCode == REQ_ALL_FILES_ACCESS) {
            if (Build.VERSION.SDK_INT >= 30) {
                Log.i(TAG, "All files access result: " + Environment.isExternalStorageManager());
            }
            return;
        }

        if (requestCode == REQ_PICK_GAME_DATA && resultCode == Activity.RESULT_OK && data != null) {
            Uri uri = data.getData();
            if (uri != null) {
                // Persist the URI permission so it survives app restarts
                final int takeFlags = data.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION;
                try {
                    getContentResolver().takePersistableUriPermission(uri, takeFlags);
                    Log.i(TAG, "Persisted SAF permission for " + uri);
                } catch (Exception e) {
                    Log.w(TAG, "Persistable URI permission not granted", e);
                }

                // SAF URIs are content:// URIs and cannot be used with fopen().
                // Convert to the real POSIX path and store it for the native engine.
                String path = treeUriToPath(uri);
                if (path == null) {
                    // Not a filesystem-backed document provider; keep the URI for display only.
                    Log.w(TAG, "Selected folder is not filesystem-backed; native engine cannot use it directly");
                    path = uri.toString();
                }
                SharedPreferences prefs = getSharedPreferences(PREFS_GAME_ROOT, Activity.MODE_PRIVATE);
                SharedPreferences.Editor editor = prefs.edit();
                editor.putString("selected_root", path);
                editor.apply();
                writeGameRootForNative(path);
                Log.i(TAG, "Game data folder selected: " + path);
            }
        }
    }
}
