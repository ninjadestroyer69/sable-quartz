package com.mfactor.openrfactor;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.UriPermission;
import android.graphics.Color;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.DocumentsContract;
import android.provider.Settings;
import android.text.InputType;
import android.util.Log;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.TextView;
import android.widget.Toast;

import org.libsdl.app.SDLActivity;

import java.io.File;
import java.io.FileOutputStream;
import java.util.ArrayList;
import java.util.List;

/**
 * MFactor - Android launcher activity.
 * Powered by the Open-rFactor engine (independent project).
 *
 * TASK035: game data folder picker (SAF), validation, persistence,
 * change/forget, plus the native engine path hand-off.
 */
public class MFactorActivity extends SDLActivity {
    private static final String TAG = "MFactor";
    private static final int REQ_PICK_GAME_DATA = 1001;
    private static final int REQ_ALL_FILES_ACCESS = 1002;
    private static final String PREFS_GAME_ROOT = "pref_game_root";
    private static final String GAME_ROOT_FILE = "game_root_path";
    private static final String DEFAULT_ROOT = "/storage/emulated/0/Download/rFactor";

    // TASK036: native-driven text input overlay (a real EditText so Gboard always attaches).
    private EditText overlayEdit;
    private volatile int overlayState;   // 0 idle, 1 active, 2 done (enter), 3 cancelled
    private volatile String overlayText;
    private AlertDialog currentDialog;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        Log.i(TAG, "MFactor onCreate (powered by Open-rFactor engine)");
        super.onCreate(savedInstanceState);

        // The native engine needs POSIX access to the user's rFactor folder.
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

        String saved = loadSavedRoot();
        if (saved != null && validateGameRoot(saved).isValid()) {
            writeGameRootForNative(saved);
            Log.i(TAG, "Restored game root: " + saved);
        } else {
            if (saved != null) Log.w(TAG, "Saved game root is no longer valid: " + saved);
            final String msg = saved == null ? "No rFactor game data folder is configured."
                    : "The previously selected folder is missing or incomplete:\n" + saved;
            getWindow().getDecorView().post(() -> showPickFolderDialog(msg));
        }

        getWindow().getDecorView().post(this::addSettingsButton);
    }

    // ---------------------------------------------------------------- picker UI

    private void showPickFolderDialog(String message) {
        try {
            showDialog(new AlertDialog.Builder(this)
                    .setTitle("MFactor game data")
                    .setMessage(message + "\n\nSelect the folder of your original rFactor installation (it contains GameData and UIData).")
                    .setPositiveButton("Select Game Data Folder", (d, w) -> requestGameDataFolder())
                    .setNeutralButton("Use Download/rFactor", (d, w) -> {
                        Validation v = validateGameRoot(DEFAULT_ROOT);
                        if (v.isValid()) saveAndUse(DEFAULT_ROOT);
                        else toast("Not valid: " + DEFAULT_ROOT + "\n" + v.describe());
                    })
                    .setNegativeButton("Quit", (d, w) -> finish())
                    .create());
        } catch (Exception e) {
            Log.e(TAG, "Dialog failed", e);
        }
    }

    /** Small settings affordance over the game surface: change / forget the folder. */
    private void addSettingsButton() {
        try {
            FrameLayout root = (FrameLayout) getWindow().getDecorView();
            TextView b = new TextView(this);
            b.setText("\u2699"); // gear
            b.setTextColor(Color.argb(180, 255, 255, 255));
            b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 22);
            b.setPadding(24, 8, 24, 24);
            FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT);
            lp.gravity = Gravity.TOP | Gravity.END;
            b.setLayoutParams(lp);
            b.setFocusable(false);
            b.setOnClickListener(v -> showManageDialog());
            root.addView(b);

            /* TASK035: capture the current screen to Download/ (the backend reads the request file). */
            TextView shot = new TextView(this);
            shot.setText("SHOT");
            shot.setTextColor(Color.argb(180, 255, 255, 255));
            shot.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
            shot.setPadding(24, 8, 24, 24);
            FrameLayout.LayoutParams lp2 = new FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT);
            lp2.gravity = Gravity.TOP | Gravity.START;
            shot.setLayoutParams(lp2);
            shot.setFocusable(false);
            shot.setOnClickListener(v -> {
                try {
                    File req = new File(getFilesDir(), ".openrfactor/shot_request");
                    req.getParentFile().mkdirs();
                    new FileOutputStream(req).close();
                    toast("Screenshot requested - saved to Download/MFactor-shot-*.tga");
                } catch (Exception e) {
                    Log.e(TAG, "screenshot request failed", e);
                }
            });
            root.addView(shot);
        } catch (Exception e) {
            Log.w(TAG, "Could not add settings button", e);
        }
    }

    private void showManageDialog() {
        String cur = loadSavedRoot();
        AlertDialog.Builder d = new AlertDialog.Builder(this)
                .setTitle("Game data folder")
                .setMessage(cur == null ? "No folder selected (engine default: " + DEFAULT_ROOT + ")"
                        : cur + (validateGameRoot(cur).isValid() ? "  (valid)" : "  (INVALID)"))
                .setPositiveButton("Change", (x, w) -> requestGameDataFolder())
                .setNeutralButton("Forget", (x, w) -> {
                    forgetRoot();
                    toast("Game data folder forgotten; the engine default is used");
                })
                .setNegativeButton("Cancel", null);
        showDialog(d.create());
    }

    // ---------------------------------------------------------------- SAF picker

    public void requestGameDataFolder() {
        try {
            Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
            intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
            intent.addFlags(Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
            startActivityForResult(intent, REQ_PICK_GAME_DATA);
        } catch (Exception e) {
            Log.e(TAG, "Failed to open folder picker", e);
            toast("Folder picker could not open");
        }
    }

    /** Convert a SAF tree URI for external storage into a real POSIX path. */
    private static String treeUriToPath(Uri treeUri) {
        if (treeUri == null || !"content".equals(treeUri.getScheme())) return null;
        if (!"com.android.externalstorage.documents".equals(treeUri.getAuthority())) return null;
        try {
            String docId = DocumentsContract.getTreeDocumentId(treeUri); // e.g. "primary:Download/rFactor"
            String[] parts = docId.split(":");
            String volume = parts[0];
            String rel = parts.length > 1 ? parts[1] : "";
            String base;
            if ("primary".equalsIgnoreCase(volume) || volume.isEmpty())
                base = Environment.getExternalStorageDirectory().getAbsolutePath();
            else
                base = "/storage/" + volume;
            String path = rel.isEmpty() ? base : base + "/" + rel;
            Log.i(TAG, "SAF tree URI " + treeUri + " -> " + path);
            return path;
        } catch (Exception e) {
            Log.e(TAG, "Tree URI conversion failed", e);
            return null;
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        /* TASK036: give focus back to the game surface after any external activity. */
        getWindow().getDecorView().post(() -> getWindow().getDecorView().requestFocus());

        if (requestCode == REQ_ALL_FILES_ACCESS) {
            if (Build.VERSION.SDK_INT >= 30)
                Log.i(TAG, "All files access result: " + Environment.isExternalStorageManager());
            return;
        }

        if (requestCode == REQ_PICK_GAME_DATA && resultCode == Activity.RESULT_OK && data != null) {
            Uri uri = data.getData();
            if (uri == null) return;
            final int takeFlags = data.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION;
            try {
                getContentResolver().takePersistableUriPermission(uri, takeFlags);
                Log.i(TAG, "Persisted SAF permission for " + uri);
            } catch (Exception e) {
                Log.w(TAG, "Persistable URI permission not granted", e);
            }
            String path = treeUriToPath(uri);
            if (path == null) {
                toast("This folder provider is not supported.\nChoose a folder on internal storage.");
                return;
            }
            Validation v = validateGameRoot(path);
            if (v.isValid()) {
                saveAndUse(path);
            } else {
                showDialog(new AlertDialog.Builder(this)
                        .setTitle("Invalid game data folder")
                        .setMessage(path + "\n\n" + v.describe()
                                + "\n\nSelect another folder.")
                        .setPositiveButton("Select another", (d, w) -> requestGameDataFolder())
                        .setNegativeButton("Cancel", null)
                        .create());
            }
        }
    }

    // ---------------------------------------------------------------- validation

    static class Validation {
        final List<String> missing = new ArrayList<>();
        final List<String> optionalMissing = new ArrayList<>();
        boolean valid;

        boolean isValid() { return valid; }

        String describe() {
            StringBuilder b = new StringBuilder();
            if (!missing.isEmpty()) {
                b.append("Missing required: ");
                for (int i = 0; i < missing.size(); i++) { if (i > 0) b.append(", "); b.append(missing.get(i)); }
            }
            if (!optionalMissing.isEmpty()) {
                if (b.length() > 0) b.append("\n");
                b.append("Missing optional: ");
                for (int i = 0; i < optionalMissing.size(); i++) { if (i > 0) b.append(", "); b.append(optionalMissing.get(i)); }
            }
            if (valid) b.insert(0, "Valid rFactor game data folder.\n");
            return b.toString();
        }
    }

    /** Required: GameData and UIData. Recommended: GameData/Locations, GameData/Vehicles, UserData, rFm. */
    private Validation validateGameRoot(String path) {
        Validation v = new Validation();
        if (path == null || path.isEmpty()) { v.missing.add("path"); return v; }
        File root = new File(path);
        if (!root.isDirectory()) { v.missing.add("folder itself (" + path + ")"); return v; }
        if (!root.canRead()) { v.missing.add("folder is not readable (storage permission?)"); return v; }

        check(v, root, "GameData", true);
        check(v, root, "UIData", true);
        check(v, new File(root, "GameData"), "Locations", false);
        check(v, new File(root, "GameData"), "Vehicles", false);
        check(v, root, "UserData", false);
        check(v, root, "rFm", false);

        // UIData/UI.OSC is the menu the engine loads (case-insensitive on the game's own listing).
        File ui = new File(root, "UIData");
        if (ui.isDirectory()) {
            String[] names = ui.list();
            boolean osc = false;
            if (names != null) for (String n : names) if (n.equalsIgnoreCase("UI.OSC")) { osc = true; break; }
            if (!osc) v.missing.add("UIData/UI.OSC");
        }
        v.valid = v.missing.isEmpty();
        return v;
    }

    private static void check(Validation v, File dir, String name, boolean required) {
        File f = new File(dir, name);
        if (f.exists()) return;
        if (required) v.missing.add(name); else v.optionalMissing.add(name);
    }

    // ---------------------------------------------------------------- persistence

    private String loadSavedRoot() {
        SharedPreferences p = getSharedPreferences(PREFS_GAME_ROOT, MODE_PRIVATE);
        return p.getString("selected_root", null);
    }

    private void saveAndUse(String path) {
        SharedPreferences.Editor e = getSharedPreferences(PREFS_GAME_ROOT, MODE_PRIVATE).edit();
        e.putString("selected_root", path);
        e.apply();
        writeGameRootForNative(path);
        toast("Game data folder set:\n" + path + "\nRestarting MFactor...");
        restartApp();
    }

    /** Restart the whole app so the native engine re-reads the game root. */
    private void restartApp() {
        try {
            Intent intent = new Intent(getApplicationContext(), MFactorActivity.class);
            int id = 123456;
            android.app.PendingIntent pi = android.app.PendingIntent.getActivity(
                    getApplicationContext(), id, intent,
                    android.app.PendingIntent.FLAG_CANCEL_CURRENT | android.app.PendingIntent.FLAG_IMMUTABLE);
            android.app.AlarmManager am = (android.app.AlarmManager) getApplicationContext().getSystemService(ALARM_SERVICE);
            if (am != null) am.set(android.app.AlarmManager.RTC, System.currentTimeMillis() + 300, pi);
        } catch (Exception e) {
            Log.e(TAG, "restartApp failed", e);
        }
        // Give the alarm a moment, then end this process (the engine reads the root only at startup).
        new android.os.Handler(getMainLooper()).postDelayed(() -> {
            finishAffinity();
            Runtime.getRuntime().exit(0);
        }, 200);
    }

    private void forgetRoot() {
        getSharedPreferences(PREFS_GAME_ROOT, MODE_PRIVATE).edit().remove("selected_root").apply();
        try {
            File f = new File(getFilesDir(), GAME_ROOT_FILE);
            new FileOutputStream(f).close(); // empty file: native falls back to the default
        } catch (Exception e) {
            Log.w(TAG, "Forget: could not clear native file", e);
        }
        try {
            for (UriPermission p : getContentResolver().getPersistedUriPermissions())
                getContentResolver().releasePersistableUriPermission(p.getUri(),
                        Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (Exception e) {
            Log.w(TAG, "Forget: could not release SAF permissions", e);
        }
    }

    /** Native engine reads this file (plat_android.c android_paths_init). */
    private void writeGameRootForNative(String path) {
        try {
            File f = new File(getFilesDir(), GAME_ROOT_FILE);
            FileOutputStream fos = new FileOutputStream(f);
            fos.write(path.getBytes("UTF-8"));
            fos.close();
            Log.i(TAG, "Native game root -> " + f.getAbsolutePath() + " = " + path);
        } catch (Exception e) {
            Log.e(TAG, "Failed to write game root file", e);
        }
    }

    private void toast(String s) {
        try { Toast.makeText(this, s, Toast.LENGTH_LONG).show(); } catch (Exception ignored) {}
    }

    private void showDialog(AlertDialog d) {
        try {
            if (currentDialog != null && currentDialog.isShowing()) currentDialog.dismiss();
            currentDialog = d;
            d.show();
        } catch (Exception e) {
            Log.e(TAG, "Dialog failed", e);
        }
    }

    // ------------------------------------------------- text input overlay (Gboard)

    /** Called from the native engine (JNI) when a text box takes the keyboard. */
    public void showTextInputOverlay(final String initial, final int maxLen) {
        runOnUiThread(() -> {
            try {
                if (overlayEdit != null) return;
                overlayText = initial == null ? "" : initial;
                overlayState = 1;
                overlayEdit = new EditText(this);
                overlayEdit.setText(overlayText);
                overlayEdit.setSelection(overlayEdit.getText().length());
                overlayEdit.setInputType(InputType.TYPE_CLASS_TEXT);
                overlayEdit.setSingleLine(true);
                overlayEdit.setImeOptions(EditorInfo.IME_ACTION_DONE);
                overlayEdit.setHint("Type here, then press Done");
                overlayEdit.setTextColor(Color.BLACK);
                overlayEdit.setBackgroundColor(Color.WHITE);
                overlayEdit.setPadding(24, 16, 24, 16);
                overlayEdit.setOnEditorActionListener((v, actionId, ev) -> { finishOverlay(true); return true; });
                overlayEdit.setOnKeyListener((v, keyCode, ev) -> {
                    if (ev.getAction() == KeyEvent.ACTION_DOWN && keyCode == KeyEvent.KEYCODE_BACK) {
                        finishOverlay(false);
                        return true;
                    }
                    return false;
                });
                FrameLayout root = (FrameLayout) getWindow().getDecorView();
                /* TASK035/036: at the TOP - the soft keyboard covers the bottom of the screen. */
                FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(
                        FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.WRAP_CONTENT);
                lp.gravity = Gravity.TOP;
                root.addView(overlayEdit, lp);
                overlayEdit.requestFocus();
                InputMethodManager imm = (InputMethodManager) getSystemService(INPUT_METHOD_SERVICE);
                if (imm != null) imm.showSoftInput(overlayEdit, InputMethodManager.SHOW_IMPLICIT);
                Log.i(TAG, "text overlay shown (max " + maxLen + ")");
            } catch (Exception e) {
                Log.e(TAG, "text overlay failed", e);
                overlayState = 3;
            }
        });
    }

    private void finishOverlay(boolean enter) {
        runOnUiThread(() -> {
            if (overlayEdit == null) return;
            overlayText = overlayEdit.getText().toString();
            overlayState = enter ? 2 : 3;
            try {
                InputMethodManager imm = (InputMethodManager) getSystemService(INPUT_METHOD_SERVICE);
                if (imm != null) imm.hideSoftInputFromWindow(overlayEdit.getWindowToken(), 0);
                ((FrameLayout) getWindow().getDecorView()).removeView(overlayEdit);
            } catch (Exception e) {
                Log.w(TAG, "text overlay cleanup", e);
            }
            overlayEdit = null;
            Log.i(TAG, "text overlay finished: " + (enter ? "enter" : "cancel"));
        });
    }

    /** Native poll: 0 idle, 1 active, 2 done (enter), 3 cancelled. */
    public int textInputOverlayState() { return overlayState; }

    /** Native takes the text once after state 2/3; resets to idle. */
    public String textInputOverlayText() {
        String t = overlayText;
        if (overlayState == 2 || overlayState == 3) overlayState = 0;
        return t == null ? "" : t;
    }

    /** Native cancel (Escape / menu closed). */
    public void cancelTextInputOverlay() {
        if (overlayEdit != null) finishOverlay(false);
        else overlayState = 3;
    }

    // ---------------------------------------------------------------- SDL wiring

    @Override
    protected String[] getLibraries() { return new String[] { "SDL3", "Open-rFactor" }; }

    @Override
    protected String getMainFunction() { return "SDL_main"; }

    @Override
    protected String[] getArguments() { return new String[0]; }
}
