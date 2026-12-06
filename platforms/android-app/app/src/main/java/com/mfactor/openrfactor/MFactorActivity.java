package com.mfactor.openrfactor;

import android.app.Activity;
import android.app.AlarmManager;
import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.UriPermission;
import android.graphics.Color;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.provider.DocumentsContract;
import android.provider.Settings;
import android.util.Log;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.KeyEvent;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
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
 * Game data folder picker (SAF), validation, persistence, change/forget,
 * native engine path hand-off, and text-input overlay for Gboard.
 */
public class MFactorActivity extends SDLActivity {
    private static final String TAG = "MFactor";
    private static final int REQ_PICK_GAME_DATA = 1001;
    private static final int REQ_ALL_FILES_ACCESS = 1002;
    private static final String PREFS_GAME_ROOT = "pref_game_root";
    private static final String GAME_ROOT_FILE = "game_root_path";
    private static final String DEFAULT_ROOT = "/storage/emulated/0/Download/rFactor";

    /* colours */
    private static final int C_CARD = 0xF2181820;
    private static final int C_STROKE = 0x33FFFFFF;
    private static final int C_TITLE = 0xFFFFFFFF;
    private static final int C_TEXT = 0xFFB4B4C0;
    private static final int C_PATH = 0xFF9FD4FF;
    private static final int C_ERR = 0xFFFF6B6B;
    private static final int C_ACCENT = 0xFFE8611C;
    private static final int C_DARK = 0xFF0E0E12;

    private static native void nativeKey(int scancode, boolean down);
    private static native void nativeSteer(float v);

    private FrameLayout cardLayer;   // scrim + card
    private boolean pendingRestart;  // the folder changed: START must restart the app
    private EditText overlayEdit;
    private volatile int overlayState;
    private volatile String overlayText;

    // ------------------------------------------------------------------ lifecycle

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        if (Build.VERSION.SDK_INT >= 30 && !Environment.isExternalStorageManager()) {
            try {
                startActivityForResult(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                        Uri.parse("package:" + getPackageName())), REQ_ALL_FILES_ACCESS);
            } catch (Exception e) {
                Log.e(TAG, "Failed to open All files access settings", e);
            }
        }

        String saved = loadSavedRoot();
        if (saved != null && validateGameRoot(saved).isValid()) {
            writeGameRootForNative(saved);
            Log.i(TAG, "Restored game root: " + saved);
            final String s0 = saved;
            getWindow().getDecorView().post(() -> showReadyCard(s0, false));
        } else {
            if (saved != null) Log.w(TAG, "Saved game root is no longer valid: " + saved);
            final String msg = saved == null ? null : "The previously selected folder is missing or incomplete.";
            getWindow().getDecorView().post(() -> showPickerCard(msg, true));
        }

        getWindow().getDecorView().post(this::addChips);
        getWindow().getDecorView().post(this::addControls);
    }

    // ------------------------------------------------------------------ modern card

    private int dp(int v) {
        return (int) TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, getResources().getDisplayMetrics());
    }

    private GradientDrawable rounded(int color, int radiusDp, int strokeColor) {
        GradientDrawable g = new GradientDrawable();
        g.setColor(color);
        g.setCornerRadius(dp(radiusDp));
        if (strokeColor != 0) g.setStroke(dp(1), strokeColor);
        return g;
    }

    private TextView button(String label, int bg, int fg, int stroke) {
        TextView b = new TextView(this);
        b.setText(label);
        b.setTextColor(fg);
        b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15);
        b.setTypeface(Typeface.DEFAULT_BOLD);
        b.setGravity(Gravity.CENTER);
        b.setPadding(dp(16), dp(12), dp(16), dp(12));
        b.setBackground(rounded(bg, 12, stroke));
        return b;
    }

    private void dismissCard() {
        if (cardLayer != null) {
            try { ((FrameLayout) getWindow().getDecorView()).removeView(cardLayer); } catch (Exception ignored) {}
            cardLayer = null;
        }
    }

    /** The modern dark card over the game: pick / manage / invalid. */
    private void showCard(String title, String message, String path, String error,
                          String primary, Runnable onPrimary,
                          String secondary, Runnable onSecondary,
                          String tertiary, Runnable onTertiary) {
        try {
            dismissCard();
            FrameLayout root = (FrameLayout) getWindow().getDecorView();
            cardLayer = new FrameLayout(this);
            cardLayer.setBackgroundColor(0xC0000000);
            cardLayer.setLayoutParams(new FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));
            cardLayer.setFocusable(false);
            cardLayer.setClickable(true);

            LinearLayout card = new LinearLayout(this);
            card.setOrientation(LinearLayout.VERTICAL);
            card.setBackground(rounded(C_CARD, 22, C_STROKE));
            int pad = dp(22);
            card.setPadding(pad, pad, pad, dp(14));

            TextView t = new TextView(this);
            t.setText(title);
            t.setTextColor(C_TITLE);
            t.setTextSize(TypedValue.COMPLEX_UNIT_SP, 24);
            t.setTypeface(Typeface.DEFAULT_BOLD);
            card.addView(t);

            if (message != null) {
                TextView m = new TextView(this);
                m.setText(message);
                m.setTextColor(C_TEXT);
                m.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
                m.setPadding(0, dp(6), 0, 0);
                card.addView(m);
            }

            if (path != null) {
                TextView chip = new TextView(this);
                chip.setText(path);
                chip.setTextColor(C_PATH);
                chip.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
                chip.setTypeface(Typeface.MONOSPACE);
                chip.setPadding(dp(12), dp(8), dp(12), dp(8));
                chip.setBackground(rounded(0x66101018, 10, 0x22FFFFFF));
                LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
                lp.topMargin = dp(12);
                chip.setLayoutParams(lp);
                card.addView(chip);
            }

            if (error != null) {
                TextView e = new TextView(this);
                e.setText(error);
                e.setTextColor(C_ERR);
                e.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
                e.setPadding(0, dp(10), 0, 0);
                card.addView(e);
            }

            LinearLayout buttons = new LinearLayout(this);
            buttons.setOrientation(LinearLayout.VERTICAL);
            buttons.setPadding(0, dp(16), 0, 0);
            card.addView(buttons);

            if (primary != null) {
                TextView b = button(primary, C_ACCENT, Color.WHITE, 0);
                b.setOnClickListener(v -> { dismissCard(); if (onPrimary != null) onPrimary.run(); });
                buttons.addView(b, rowLp());
            }
            if (secondary != null) {
                TextView b = button(secondary, 0x22FFFFFF, Color.WHITE, 0x44FFFFFF);
                b.setOnClickListener(v -> { dismissCard(); if (onSecondary != null) onSecondary.run(); });
                buttons.addView(b, rowLp());
            }
            if (tertiary != null) {
                TextView b = button(tertiary, Color.TRANSPARENT, C_TEXT, 0);
                b.setOnClickListener(v -> { dismissCard(); if (onTertiary != null) onTertiary.run(); });
                buttons.addView(b, rowLp());
            }

            FrameLayout.LayoutParams clp = new FrameLayout.LayoutParams(dp(360), FrameLayout.LayoutParams.WRAP_CONTENT);
            clp.gravity = Gravity.CENTER;
            cardLayer.addView(card, clp);
            root.addView(cardLayer);
        } catch (Exception e) {
            Log.e(TAG, "Card failed", e);
        }
    }

    private LinearLayout.LayoutParams rowLp() {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.topMargin = dp(8);
        return lp;
    }

    private void showPickerCard(String note, boolean canQuit) {
        showCard("MFactor",
                note != null ? note : "Choose the folder of your original rFactor installation (it contains GameData and UIData).",
                loadSavedRoot() != null ? loadSavedRoot() : "default: " + DEFAULT_ROOT,
                null,
                "Browse folders", this::requestGameDataFolder,
                "Use Download/rFactor", () -> {
                    Validation v = validateGameRoot(DEFAULT_ROOT);
                    if (v.isValid()) saveAndUse(DEFAULT_ROOT);
                    else showCard("MFactor", "That folder is not a valid rFactor installation.", DEFAULT_ROOT, v.describe(),
                            "Browse folders", this::requestGameDataFolder, null, null, "Cancel", null);
                },
                canQuit ? "Quit" : "Cancel", canQuit ? this::finish : null);
    }

    /** Folder accepted: START (restarts if the root changed), Change, or Mods/graphics info. */
    private void showReadyCard(String path, boolean restartNeeded) {
        pendingRestart = restartNeeded;
        String mods = modsLine(path);
        String gfx = graphicsLine();
        showCard("MFactor",
                (restartNeeded ? "Game data folder set - START restarts MFactor to load it." : "Ready to play.") + "\n\n" + mods + "\n" + gfx,
                path, null,
                restartNeeded ? "OK \u00b7 START (restart)" : "START", () -> { if (pendingRestart) restartApp(); },
                "Change folder", this::requestGameDataFolder,
                "Cancel", null);
    }

    private String modsLine(String root) {
        File mods = new File(root, "Mods");
        int n = 0;
        if (mods.isDirectory()) {
            String[] l = mods.list();
            if (l != null) n = l.length;
        }
        return "Mods: " + mods.getPath() + (mods.isDirectory() ? "  (" + n + " items)" : "  (no Mods folder)");
    }

    private String graphicsLine() {
        android.util.DisplayMetrics dm = getResources().getDisplayMetrics();
        return "Graphics: OpenGL ES 2.0  \u00b7  " + dm.widthPixels + "\u00d7" + dm.heightPixels + "  \u00b7  landscape";
    }

    private void showManageCard() {
        String cur = loadSavedRoot();
        Validation v = cur != null ? validateGameRoot(cur) : null;
        showCard("Game data",
                cur == null ? "No folder selected - the engine uses its default." : (v.isValid() ? "Valid rFactor installation." : "The selected folder is not valid."),
                cur != null ? cur : DEFAULT_ROOT,
                (v != null && !v.isValid()) ? v.describe() : null,
                "Change folder", this::requestGameDataFolder,
                "Forget", () -> {
                    forgetRoot();
                    toast("Folder forgotten");
                },
                "Cancel", null);
    }

    // ------------------------------------------------------------------ chips

    private void addChips() {
        try {
            FrameLayout root = (FrameLayout) getWindow().getDecorView();
            TextView set = chip("\u2699");
            set.setOnClickListener(v -> showManageCard());
            TextView shot = chip("\u25C9");
            shot.setOnClickListener(v -> {
                try {
                    File req = new File(getFilesDir(), ".openrfactor/shot_request");
                    req.getParentFile().mkdirs();
                    new FileOutputStream(req).close();
                    toast("Screenshot -> Download/MFactor-shot-*.tga");
                } catch (Exception e) {
                    Log.e(TAG, "screenshot request failed", e);
                }
            });
            FrameLayout.LayoutParams a = new FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT);
            a.gravity = Gravity.TOP | Gravity.END;
            a.topMargin = dp(6);
            a.rightMargin = dp(10);
            root.addView(set, a);
            FrameLayout.LayoutParams b = new FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT);
            b.gravity = Gravity.TOP | Gravity.START;
            b.topMargin = dp(6);
            b.leftMargin = dp(10);
            root.addView(shot, b);
        } catch (Exception e) {
            Log.w(TAG, "Could not add chips", e);
        }
    }

    private TextView chip(String label) {
        TextView b = new TextView(this);
        b.setText(label);
        b.setTextColor(0xB0FFFFFF);
        b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        b.setGravity(Gravity.CENTER);
        b.setPadding(dp(10), dp(3), dp(10), dp(4));
        b.setAlpha(0.45f);
        b.setBackground(rounded(0x44000000, 12, 0x14FFFFFF));
        b.setFocusable(false);
        return b;
    }

    // ------------------------------------------------------------------ touch controls (draggable)

    /* SDL scancodes */
    private static final int SC_UP = 82, SC_DOWN = 81, SC_LEFT = 80, SC_RIGHT = 79;
    private static final int SC_A = 4, SC_Z = 29, SC_C = 6, SC_RETURN = 40, SC_ESCAPE = 41;

    private static final String PREFS_CTL = "pref_ctl_layout";
    private boolean editMode;   // drag the controls instead of pressing them

    private SharedPreferences ctlPrefs() { return getSharedPreferences(PREFS_CTL, MODE_PRIVATE); }

    private View ctrlButton(String name, String label, int sc, int wDp, int hDp, float dx, float dy) {
        TextView b = new TextView(this);
        b.setText(label);
        b.setTextColor(0xCCFFFFFF);
        b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        b.setTypeface(Typeface.DEFAULT_BOLD);
        b.setGravity(Gravity.CENTER);
        b.setAlpha(0.5f);
        b.setBackground(rounded(0x55000000, 14, 0x22FFFFFF));
        b.setOnTouchListener((v, e) -> {
            if (editMode) return dragControl(name, v, e);
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) { nativeKey(sc, true); v.setAlpha(0.95f); return true; }
            if (a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_CANCEL) { nativeKey(sc, false); v.setAlpha(0.5f); return true; }
            return false;
        });
        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(dp(wDp), dp(hDp));
        lp.gravity = Gravity.TOP | Gravity.START;
        b.setLayoutParams(lp);
        return b;
    }

    /** Place a control at its saved position (fractions of the screen), or the default. */
    private void placeControl(String name, View v, float dx, float dy) {
        FrameLayout root = (FrameLayout) getWindow().getDecorView();
        root.addView(v);
        root.post(() -> {
            float fx = ctlPrefs().getFloat(name + "_x", dx);
            float fy = ctlPrefs().getFloat(name + "_y", dy);
            v.setX(fx * root.getWidth());
            v.setY(fy * root.getHeight());
        });
    }

    /** In edit mode: drag, and save on release. */
    private boolean dragControl(String name, View v, MotionEvent e) {
        FrameLayout root = (FrameLayout) getWindow().getDecorView();
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                v.setTag(new float[]{ e.getRawX(), e.getRawY(), v.getX(), v.getY() });
                v.setAlpha(0.95f);
                return true;
            case MotionEvent.ACTION_MOVE: {
                float[] t = (float[]) v.getTag();
                if (t == null) return true;
                float x = t[2] + (e.getRawX() - t[0]);
                float y = t[3] + (e.getRawY() - t[1]);
                x = Math.max(0, Math.min(root.getWidth() - v.getWidth(), x));
                y = Math.max(0, Math.min(root.getHeight() - v.getHeight(), y));
                v.setX(x);
                v.setY(y);
                return true;
            }
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_CANCEL:
                v.setAlpha(0.5f);
                if (root.getWidth() > 0 && root.getHeight() > 0) {
                    ctlPrefs().edit()
                            .putFloat(name + "_x", v.getX() / root.getWidth())
                            .putFloat(name + "_y", v.getY() / root.getHeight())
                            .apply();
                }
                return true;
        }
        return true;
    }

    private void addControls() {
        try {
            SteerPad pad = new SteerPad(this);
            pad.setOnTouchListener((v, e) -> {
                if (!editMode) return false;      // normal: the pad steers in onTouchEvent
                return dragControl("pad", v, e);
            });
            FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(dp(140), dp(140));
            lp.gravity = Gravity.TOP | Gravity.START;
            pad.setLayoutParams(lp);
            placeControl("pad", pad, 0.01f, 0.72f);

            placeControl("gas",   ctrlButton("gas",   "GAS",        SC_UP,     92, 70, 0.88f, 0.72f), 0.88f, 0.72f);
            placeControl("brake", ctrlButton("brake", "BRAKE",      SC_DOWN,   92, 54, 0.88f, 0.87f), 0.88f, 0.87f);
            placeControl("sup",   ctrlButton("sup",   "\u25b2 SHIFT", SC_A,      70, 40, 0.78f, 0.72f), 0.78f, 0.72f);
            placeControl("sdn",   ctrlButton("sdn",   "\u25bc SHIFT", SC_Z,      70, 40, 0.78f, 0.87f), 0.78f, 0.87f);
            placeControl("cam",   ctrlButton("cam",   "CAM",        SC_C,      56, 40, 0.70f, 0.72f), 0.70f, 0.72f);
            placeControl("ok",    ctrlButton("ok",    "OK",         SC_RETURN, 56, 40, 0.70f, 0.87f), 0.70f, 0.87f);
            placeControl("esc",   ctrlButton("esc",   "ESC",        SC_ESCAPE, 56, 40, 0.62f, 0.72f), 0.62f, 0.72f);

            /* edit toggle */
            TextView ed = chip("\u270e EDIT");
            ed.setOnClickListener(v -> {
                editMode = !editMode;
                ed.setAlpha(editMode ? 1.0f : 0.45f);
                toast(editMode ? "Drag the controls; tap EDIT again to save" : "Layout saved");
            });
            FrameLayout.LayoutParams elp = new FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT);
            elp.gravity = Gravity.TOP | Gravity.CENTER_HORIZONTAL;
            elp.topMargin = dp(6);
            ((FrameLayout) getWindow().getDecorView()).addView(ed, elp);
        } catch (Exception e) {
            Log.w(TAG, "Could not add controls", e);
        }
    }

    /** Horizontal analog steering pad. */
    private static class SteerPad extends View {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private float knob;   // -1..1
        private boolean active;

        SteerPad(Context c) { super(c); }

        @Override
        protected void onDraw(Canvas cv) {
            float cx = getWidth() / 2f, cy = getHeight() / 2f, r = Math.min(cx, cy) - 8;
            if (r <= 0) return;
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(3f);
            paint.setColor(0x33FFFFFF);
            cv.drawCircle(cx, cy, r, paint);
            paint.setColor(0x22000000);
            cv.drawLine(cx - r, cy, cx + r, cy, paint);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(active ? 0x99E8611C : 0x55FFFFFF);
            cv.drawCircle(cx + knob * r, cy, r * 0.28f, paint);
        }

        @Override
        public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_MOVE) {
                float cx = getWidth() / 2f, r = Math.min(cx, getHeight() / 2f) - 8;
                if (r <= 0) return false;
                knob = Math.max(-1f, Math.min(1f, (e.getX() - cx) / r));
                active = true;
                nativeSteer(knob);
                invalidate();
                return true;
            }
            if (a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_CANCEL) {
                knob = 0; active = false;
                nativeSteer(0);
                invalidate();
                return true;
            }
            return super.onTouchEvent(e);
        }
    }

    // ------------------------------------------------------------------ SAF picker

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

    private static String treeUriToPath(Uri treeUri) {
        if (treeUri == null || !"content".equals(treeUri.getScheme())) return null;
        if (!"com.android.externalstorage.documents".equals(treeUri.getAuthority())) return null;
        try {
            String docId = DocumentsContract.getTreeDocumentId(treeUri);
            String[] parts = docId.split(":");
            String volume = parts[0];
            String rel = parts.length > 1 ? parts[1] : "";
            String base = ("primary".equalsIgnoreCase(volume) || volume.isEmpty())
                    ? Environment.getExternalStorageDirectory().getAbsolutePath()
                    : "/storage/" + volume;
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
            } catch (Exception e) {
                Log.w(TAG, "Persistable URI permission not granted", e);
            }
            String path = treeUriToPath(uri);
            if (path == null) {
                showCard("MFactor", "This folder provider is not supported.", uri.toString(),
                        "Choose a folder on internal storage.", "Browse folders", this::requestGameDataFolder, null, null, "Cancel", null);
                return;
            }
            Validation v = validateGameRoot(path);
            if (v.isValid()) {
                saveAndUse(path);
            } else {
                final String p = path;
                showCard("Invalid game data folder", "Select another folder.", p, v.describe(),
                        "Select another", this::requestGameDataFolder, null, null, "Cancel", null);
            }
        }
    }

    // ------------------------------------------------------------------ validation

    static class Validation {
        final List<String> missing = new ArrayList<>();
        final List<String> optionalMissing = new ArrayList<>();
        boolean valid;

        boolean isValid() { return valid; }

        String describe() {
            StringBuilder b = new StringBuilder();
            if (!missing.isEmpty()) {
                b.append("Missing: ");
                for (int i = 0; i < missing.size(); i++) { if (i > 0) b.append(", "); b.append(missing.get(i)); }
            }
            if (!optionalMissing.isEmpty()) {
                if (b.length() > 0) b.append("\n");
                b.append("Optional missing: ");
                for (int i = 0; i < optionalMissing.size(); i++) { if (i > 0) b.append(", "); b.append(optionalMissing.get(i)); }
            }
            return b.toString();
        }
    }

    private Validation validateGameRoot(String path) {
        Validation v = new Validation();
        if (path == null || path.isEmpty()) { v.missing.add("path"); return v; }
        File root = new File(path);
        if (!root.isDirectory()) { v.missing.add("folder itself"); return v; }
        if (!root.canRead()) { v.missing.add("folder is not readable (storage permission?)"); return v; }

        check(v, root, "GameData", true);
        check(v, root, "UIData", true);
        check(v, new File(root, "GameData"), "Locations", false);
        check(v, new File(root, "GameData"), "Vehicles", false);
        check(v, root, "UserData", false);
        check(v, root, "rFm", false);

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

    // ------------------------------------------------------------------ persistence

    private String loadSavedRoot() {
        SharedPreferences p = getSharedPreferences(PREFS_GAME_ROOT, MODE_PRIVATE);
        return p.getString("selected_root", null);
    }

    private void saveAndUse(String path) {
        getSharedPreferences(PREFS_GAME_ROOT, MODE_PRIVATE).edit().putString("selected_root", path).apply();
        writeGameRootForNative(path);
        showReadyCard(path, true);
    }

    private void forgetRoot() {
        getSharedPreferences(PREFS_GAME_ROOT, MODE_PRIVATE).edit().remove("selected_root").apply();
        try {
            new FileOutputStream(new File(getFilesDir(), GAME_ROOT_FILE)).close();
        } catch (Exception e) {
            Log.w(TAG, "Forget: could not clear native file", e);
        }
        try {
            for (UriPermission p : getContentResolver().getPersistedUriPermissions())
                getContentResolver().releasePersistableUriPermission(p.getUri(), Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (Exception e) {
            Log.w(TAG, "Forget: could not release SAF permissions", e);
        }
    }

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

    private void restartApp() {
        try {
            Intent intent = new Intent(getApplicationContext(), MFactorActivity.class);
            PendingIntent pi = PendingIntent.getActivity(getApplicationContext(), 123456, intent,
                    PendingIntent.FLAG_CANCEL_CURRENT | PendingIntent.FLAG_IMMUTABLE);
            AlarmManager am = (AlarmManager) getApplicationContext().getSystemService(Context.ALARM_SERVICE);
            if (am != null) am.set(AlarmManager.RTC, System.currentTimeMillis() + 300, pi);
        } catch (Exception e) {
            Log.e(TAG, "restartApp failed", e);
        }
        new Handler(Looper.getMainLooper()).postDelayed(() -> {
            finishAffinity();
            Runtime.getRuntime().exit(0);
        }, 200);
    }

    private void toast(String s) {
        try { Toast.makeText(this, s, Toast.LENGTH_SHORT).show(); } catch (Exception ignored) {}
    }

    // ------------------------------------------------------------------ text input overlay (Gboard)

    public void showTextInputOverlay(final String initial, final int maxLen) {
        runOnUiThread(() -> {
            try {
                if (overlayEdit != null) return;
                overlayText = initial == null ? "" : initial;
                overlayState = 1;
                overlayEdit = new EditText(this);
                overlayEdit.setText(overlayText);
                overlayEdit.setSelection(overlayEdit.getText().length());
                overlayEdit.setInputType(android.text.InputType.TYPE_CLASS_TEXT);
                overlayEdit.setSingleLine(true);
                overlayEdit.setImeOptions(EditorInfo.IME_ACTION_DONE);
                overlayEdit.setHint("Type here, then Done");
                overlayEdit.setTextColor(Color.BLACK);
                overlayEdit.setBackgroundColor(Color.WHITE);
                overlayEdit.setPadding(dp(16), dp(10), dp(16), dp(10));
                overlayEdit.setOnEditorActionListener((v, actionId, ev) -> { finishOverlay(true); return true; });
                overlayEdit.setOnKeyListener((v, keyCode, ev) -> {
                    if (ev.getAction() == KeyEvent.ACTION_DOWN && keyCode == KeyEvent.KEYCODE_BACK) { finishOverlay(false); return true; }
                    return false;
                });
                FrameLayout root = (FrameLayout) getWindow().getDecorView();
                FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(
                        FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.WRAP_CONTENT);
                lp.gravity = Gravity.TOP;
                root.addView(overlayEdit, lp);
                overlayEdit.requestFocus();
                InputMethodManager imm = (InputMethodManager) getSystemService(INPUT_METHOD_SERVICE);
                if (imm != null) imm.showSoftInput(overlayEdit, InputMethodManager.SHOW_IMPLICIT);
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
        });
    }

    public int textInputOverlayState() { return overlayState; }

    public String textInputOverlayText() {
        String t = overlayText;
        if (overlayState == 2 || overlayState == 3) overlayState = 0;
        return t == null ? "" : t;
    }

    public void cancelTextInputOverlay() {
        if (overlayEdit != null) finishOverlay(false);
        else overlayState = 3;
    }

    // ------------------------------------------------------------------ SDL wiring

    @Override
    protected String[] getLibraries() { return new String[] { "SDL3", "Open-rFactor" }; }

    @Override
    protected String getMainFunction() { return "SDL_main"; }

    @Override
    protected String[] getArguments() { return new String[0]; }
}
