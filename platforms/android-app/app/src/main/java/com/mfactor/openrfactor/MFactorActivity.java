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
    private static final int REQ_IMPORT_MOD = 1003;
    private static final int REQ_IMPORT_MOD_DIR = 1004;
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

    /** Touch trace to Download/MFactor-touch.txt (readable without a PC). */
    private static void touchLog(String what) {
        try {
            FileOutputStream fos = new FileOutputStream(new File("/storage/emulated/0/Download/MFactor-touch.txt"), true);
            fos.write((what + "\n").getBytes());
            fos.close();
        } catch (Exception ignored) {}
    }
    private static native void nativeSteer(float v);
    private static native void nativeLook(float x, float y);
    private static native void nativeAxis(int axis, float value);

    private boolean pendingRestart;  // the folder changed: START must restart the app
    private EditText overlayEdit;
    private volatile int overlayState;
    private volatile String overlayText;

    // ------------------------------------------------------------------ lifecycle

    /** Hide the status and navigation bars (the game wants the whole screen). */
    private void immersiveFullscreen() {
        try {
            if (Build.VERSION.SDK_INT >= 30) {
                getWindow().setDecorFitsSystemWindows(false);
                android.view.WindowInsetsController c = getWindow().getInsetsController();
                if (c != null) {
                    c.hide(android.view.WindowInsets.Type.systemBars());
                    c.setSystemBarsBehavior(android.view.WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                }
            } else {
                getWindow().getDecorView().setSystemUiVisibility(
                        View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN
                        | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                        | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
            }
        } catch (Exception e) {
            Log.w(TAG, "immersive fullscreen failed", e);
        }
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        immersiveFullscreen();

        String saved = loadSavedRoot();
        if (saved != null && validateGameRoot(saved).isValid()) {
            /* Usable folder remembered: straight to the game menu, no prompt. */
            writeGameRootForNative(saved);
            Log.i(TAG, "Restored game root: " + saved);
        } else if (saved != null) {
            Log.w(TAG, "Saved game root is no longer usable: " + saved);
            getWindow().getDecorView().post(() -> showPickerPage("The selected folder is not accessible any more."));
        } else {
            getWindow().getDecorView().post(() -> showPickerPage(null));
        }

        getWindow().getDecorView().post(this::addChips);
        getWindow().getDecorView().post(this::addControls);
    }

    // ------------------------------------------------------------------ full-screen pages

    private LinearLayout pageLayer;

    private static class Row {
        final String label;
        final Runnable action;
        final int colour;
        Row(String label, Runnable action, int colour) { this.label = label; this.action = action; this.colour = colour; }
    }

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

    private void dismissPage() {
        if (pageLayer != null) {
            try { ((FrameLayout) getWindow().getDecorView()).removeView(pageLayer); } catch (Exception ignored) {}
            pageLayer = null;
        }
    }

    private void pageRow(LinearLayout page, Row r) {
        TextView b = new TextView(this);
        b.setText(r.label);
        b.setTextColor(r.colour);
        b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 19);
        b.setTypeface(Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD));
        b.setPadding(dp(16), dp(15), dp(16), dp(15));
        GradientDrawable g = rounded(0x14FFFFFF, 10, 0x10FFFFFF);
        b.setBackground(g);
        b.setOnClickListener(v -> {
            g.setColor(0x33E8611C);
            b.postDelayed(() -> {
                dismissPage();
                if (r.action != null) r.action.run();
            }, 90);
        });
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.topMargin = dp(10);
        page.addView(b, lp);
    }

    /** A full-screen menu page in the game's style (not a floating dialog). */
    private void showPage(String title, String subtitle, String path, String error, final Row... rows) {
        try {
            dismissPage();
            FrameLayout root = (FrameLayout) getWindow().getDecorView();
            LinearLayout page = new LinearLayout(this);
            page.setOrientation(LinearLayout.VERTICAL);
            page.setBackgroundColor(0xF00C0C10);
            page.setPadding(dp(48), dp(32), dp(48), dp(32));
            page.setClickable(true);

            TextView t = new TextView(this);
            t.setText(title);
            t.setTextColor(0xFFFFFFFF);
            t.setTextSize(TypedValue.COMPLEX_UNIT_SP, 36);
            t.setTypeface(Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD_ITALIC));
            page.addView(t);

            if (subtitle != null) {
                TextView st = new TextView(this);
                st.setText(subtitle);
                st.setTextColor(0xFF9A9AA6);
                st.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
                st.setPadding(0, dp(4), 0, 0);
                page.addView(st);
            }

            if (path != null) {
                TextView chip = new TextView(this);
                chip.setText(path);
                chip.setTextColor(0xFF9FD4FF);
                chip.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
                chip.setTypeface(Typeface.MONOSPACE);
                chip.setPadding(dp(12), dp(8), dp(12), dp(8));
                chip.setBackground(rounded(0x66101018, 8, 0x22FFFFFF));
                LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
                lp.topMargin = dp(14);
                page.addView(chip, lp);
            }

            if (error != null) {
                TextView e = new TextView(this);
                e.setText(error);
                e.setTextColor(0xFFFF6B6B);
                e.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
                e.setPadding(0, dp(8), 0, 0);
                page.addView(e);
            }

            TextView gap = new TextView(this);
            gap.setPadding(0, dp(10), 0, 0);
            page.addView(gap);
            for (Row r : rows) pageRow(page, r);

            root.addView(page, new FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));
            pageLayer = page;
        } catch (Exception e) {
            Log.e(TAG, "Page failed", e);
        }
    }

    /** Where the player is if the remembered folder cannot be used. */
    private void showPickerPage(String note) {
        String cur = loadSavedRoot();
        showPage("MFactor",
                (note != null ? note + " " : "") + "Select your original rFactor installation folder.",
                cur != null ? cur : "default: " + DEFAULT_ROOT,
                null,
                new Row("Select Game Data Folder", this::requestGameDataFolder, 0xFFFFFFFF),
                new Row("Use Download/rFactor", () -> {
                    Validation v = validateGameRoot(DEFAULT_ROOT);
                    if (v.isValid()) saveAndUse(DEFAULT_ROOT);
                    else showPickerPage("That folder is not a valid rFactor installation: " + v.describe());
                }, 0xFFD8D8E0),
                new Row("Quit", this::finish, 0xFF9A9AA6));
    }

    /** Folder accepted: START (restarts when the root changed), Change, Mods/graphics. */
    private void showReadyPage(String path, boolean restartNeeded) {
        pendingRestart = restartNeeded;
        showPage("MFactor",
                (restartNeeded ? "Game data folder set." : "Ready to play.") + "\n" + modsLine(path) + "\n" + graphicsLine(),
                path, null,
                new Row(restartNeeded ? "START  (restart)" : "START", () -> { if (pendingRestart) restartApp(); }, 0xFFE8611C),
                new Row("Change folder", this::requestGameDataFolder, 0xFFFFFFFF),
                new Row("Cancel", null, 0xFF9A9AA6));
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

    private void showManagePage() {
        String cur = loadSavedRoot();
        Validation v = cur != null ? validateGameRoot(cur) : null;
        showPage("Game data",
                cur == null ? "No folder selected - the engine uses its default." :
                        (v.isValid() ? "Valid rFactor installation." : "The selected folder is not valid."),
                cur != null ? cur : DEFAULT_ROOT,
                (v != null && !v.isValid()) ? v.describe() : null,
                new Row("Change folder", this::requestGameDataFolder, 0xFFFFFFFF),
                new Row("Import mod (.zip)", this::requestModZip, 0xFFFFFFFF),
                new Row("Import mod (folder)", this::requestModFolder, 0xFFFFFFFF),
                new Row("Forget folder", () -> { forgetRoot(); toast("Folder forgotten"); }, 0xFFFF8080),
                new Row("Back to game", null, 0xFF9A9AA6));
    }

    // ------------------------------------------------------------------ chips

    /** MENU / SHOT / EDIT stacked on the left edge (large tap targets). */
    private void addChips() {
        if (true) return; // SimControls draws its own buttons
        try {
            FrameLayout root = (FrameLayout) getWindow().getDecorView();
            LinearLayout col = new LinearLayout(this);
            col.setOrientation(LinearLayout.VERTICAL);

            TextView menu = chip("MENU");
            menu.setOnClickListener(v -> showManagePage());
            TextView shot = chip("SHOT");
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
            TextView ed = chip("EDIT");
            ed.setOnClickListener(v -> {
                editMode = !editMode;
                ed.setAlpha(editMode ? 1.0f : 0.45f);
                toast(editMode ? "Drag the controls; tap EDIT again to save" : "Layout saved");
            });

            TextView back = chip("BACK");
            back.setOnClickListener(v -> {
                nativeKey(SC_ESCAPE, true);
                v.postDelayed(() -> nativeKey(SC_ESCAPE, false), 150);
            });

            col.addView(menu, chipLp());
            col.addView(back, chipLp());
            col.addView(shot, chipLp());
            col.addView(ed, chipLp());

            FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT);
            lp.gravity = Gravity.CENTER_VERTICAL | Gravity.START;
            lp.leftMargin = dp(8);
            root.addView(col, lp);
        } catch (Exception e) {
            Log.w(TAG, "Could not add chips", e);
        }
    }

    private LinearLayout.LayoutParams chipLp() {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(dp(64), dp(44));
        lp.topMargin = dp(6);
        return lp;
    }

    private TextView chip(String label) {
        TextView b = new TextView(this);
        b.setText(label);
        b.setTextColor(0xCCFFFFFF);
        b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11);
        b.setTypeface(Typeface.DEFAULT_BOLD);
        b.setGravity(Gravity.CENTER);
        b.setAlpha(0.55f);
        b.setBackground(rounded(0x44000000, 12, 0x22FFFFFF));
        b.setFocusable(false);
        return b;
    }

    // ------------------------------------------------------------------ touch controls (draggable)

    /* SDL scancodes, chosen for the engine's own pad defaults
       (controls.c: accelerate CROSS, brake SQUARE, shift RTRIGGER/LTRIGGER, cameras TRIANGLE) */
    private static final int SC_RETURN = 40, SC_ESCAPE = 41, SC_SPACE = 44;
    private static final int SC_UP = 82, SC_DOWN = 81, SC_LEFT = 80, SC_RIGHT = 79;
    private static final int SC_LSHIFT = 225, SC_LCTRL = 224, SC_BACKSPACE = 42;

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
        applyPosition(root, name, v, dx, dy, 0);
    }

    private void applyPosition(FrameLayout root, String name, View v, float dx, float dy, int attempt) {
        if (root.getWidth() <= 0 || root.getHeight() <= 0) {
            if (attempt < 20) root.postDelayed(() -> applyPosition(root, name, v, dx, dy, attempt + 1), 250);
            return;
        }
        float fx = ctlPrefs().getFloat(name + "_x", dx);
        float fy = ctlPrefs().getFloat(name + "_y", dy);
        v.setX(fx * root.getWidth());
        v.setY(fy * root.getHeight());
        Log.i(TAG, "control " + name + " at " + v.getX() + "," + v.getY());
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
        if (true) { // the sim-racing layout replaces the old one below
            SimControls.add(this, new SimControls.Input() {
                @Override public void key(int sc, boolean down) { nativeKey(sc, down); }
                @Override public void steer(float v) { nativeSteer(v); }
                @Override public void look(float x, float y) { nativeLook(x, y); }
                @Override public void axis(int axis, float value) { nativeAxis(axis, value); }
                @Override public void menu() { showManagePage(); }
            });
            return;
        }
        try {
            LookPad look = new LookPad(this);
            FrameLayout.LayoutParams llp = new FrameLayout.LayoutParams(dp(120), dp(120));
            llp.gravity = Gravity.TOP | Gravity.START;
            look.setLayoutParams(llp);
            placeControl("look", look, 0.70f, 0.30f);

            SteerPad pad = new SteerPad(this);
            pad.setOnTouchListener((v, e) -> {
                if (!editMode) return false;      // normal: the pad steers in onTouchEvent
                return dragControl("pad", v, e);
            });
            FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(dp(140), dp(140));
            lp.gravity = Gravity.TOP | Gravity.START;
            pad.setLayoutParams(lp);
            placeControl("pad", pad, 0.01f, 0.72f);

            /* Arrow-key steering, in addition to the analog pad. */
            placeControl("left",  ctrlButton("left",  "\u25c0", SC_LEFT,  52, 52, 0.01f, 0.65f), 0.01f, 0.65f);
            placeControl("right", ctrlButton("right", "\u25b6", SC_RIGHT, 52, 52, 0.13f, 0.65f), 0.13f, 0.65f);

            /* GAS / BRAKE as Up / Down: button AND LY axis for the common bindings */
            placeControl("gas",   ctrlButton("gas",   "GAS",        SC_UP,        92, 70, 0.88f, 0.72f), 0.88f, 0.72f);
            placeControl("brake", ctrlButton("brake", "BRAKE",      SC_DOWN,      92, 54, 0.88f, 0.87f), 0.88f, 0.87f);
            placeControl("sup",   ctrlButton("sup",   "\u25b2 SHIFT", SC_LSHIFT,    70, 40, 0.78f, 0.72f), 0.78f, 0.72f);
            placeControl("sdn",   ctrlButton("sdn",   "\u25bc SHIFT", SC_LCTRL,     70, 40, 0.78f, 0.87f), 0.78f, 0.87f);
            placeControl("cam",   ctrlButton("cam",   "CAM",        SC_BACKSPACE, 56, 40, 0.70f, 0.72f), 0.70f, 0.72f);
            placeControl("ok",    ctrlButton("ok",    "OK",         SC_RETURN,    56, 40, 0.70f, 0.87f), 0.70f, 0.87f);
            placeControl("esc",   ctrlButton("esc",   "ESC",        SC_ESCAPE,    56, 40, 0.62f, 0.72f), 0.62f, 0.72f);

        } catch (Exception e) {
            Log.w(TAG, "Could not add controls", e);
        }
    }

    /** Two-axis look pad (right stick): look around in the car. */
    private static class LookPad extends View {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private float kx, ky;
        private boolean active;

        LookPad(Context c) { super(c); }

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
            cv.drawLine(cx, cy - r, cx, cy + r, paint);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(active ? 0x99E8611C : 0x55FFFFFF);
            cv.drawCircle(cx + kx * r, cy + ky * r, r * 0.25f, paint);
        }

        @Override
        public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_MOVE) {
                float cx = getWidth() / 2f, cy = getHeight() / 2f, r = Math.min(cx, cy) - 8;
                if (r <= 0) return false;
                kx = Math.max(-1f, Math.min(1f, (e.getX() - cx) / r));
                ky = Math.max(-1f, Math.min(1f, (e.getY() - cy) / r));
                active = true;
                nativeLook(kx, ky);
                invalidate();
                return true;
            }
            if (a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_CANCEL) {
                kx = ky = 0; active = false;
                nativeLook(0, 0);
                invalidate();
                return true;
            }
            return super.onTouchEvent(e);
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
                touchLog("steer " + knob);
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
        /* Ask for All files access only now, not at launch. */
        if (Build.VERSION.SDK_INT >= 30 && !Environment.isExternalStorageManager()) {
            try {
                startActivityForResult(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                        Uri.parse("package:" + getPackageName())), REQ_ALL_FILES_ACCESS);
                return;
            } catch (Exception e) {
                Log.e(TAG, "Failed to open All files access settings", e);
            }
        }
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
            if (Build.VERSION.SDK_INT < 30 || Environment.isExternalStorageManager()) {
                getWindow().getDecorView().postDelayed(this::requestGameDataFolder, 300);
            }
            return;
        }

        if (requestCode == REQ_IMPORT_MOD && resultCode == Activity.RESULT_OK && data != null && data.getData() != null) {
            final Uri u = data.getData();
            new Thread(() -> importModZip(u)).start();
            return;
        }

        if (requestCode == REQ_IMPORT_MOD_DIR && resultCode == Activity.RESULT_OK && data != null && data.getData() != null) {
            final Uri u = data.getData();
            new Thread(() -> importModFolder(u)).start();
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
                showPage("MFactor", "This folder provider is not supported. Choose a folder on internal storage.",
                        uri.toString(), null,
                        new Row("Select Game Data Folder", this::requestGameDataFolder, 0xFFFFFFFF),
                        new Row("Cancel", null, 0xFF9A9AA6));
                return;
            }
            Validation v = validateGameRoot(path);
            if (v.isValid()) {
                saveAndUse(path);
            } else {
                final String p = path;
                showPage("Invalid game data folder", "Select another folder.", p, v.describe(),
                        new Row("Select another folder", this::requestGameDataFolder, 0xFFFFFFFF),
                        new Row("Cancel", null, 0xFF9A9AA6));
            }
        }
    }

    // ------------------------------------------------------------------ mod import

    private void requestModZip() {
        String root = loadSavedRoot();
        if (root == null || !validateGameRoot(root).isValid()) {
            toast("Select a valid game data folder first");
            return;
        }
        try {
            Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            i.addCategory(Intent.CATEGORY_OPENABLE);
            i.setType("*/*");
            i.putExtra(Intent.EXTRA_MIME_TYPES, new String[] { "application/zip", "application/x-zip-compressed", "application/octet-stream" });
            startActivityForResult(i, REQ_IMPORT_MOD);
        } catch (Exception e) {
            Log.e(TAG, "mod picker failed", e);
        }
    }

    private void requestModFolder() {
        String root = loadSavedRoot();
        if (root == null || !validateGameRoot(root).isValid()) {
            toast("Select a valid game data folder first");
            return;
        }
        try {
            Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
            i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
            startActivityForResult(i, REQ_IMPORT_MOD_DIR);
        } catch (Exception e) {
            Log.e(TAG, "folder picker failed", e);
        }
    }

    /** Copy a picked folder into <game root>/Mods/<folder name>; never overwrite an existing file. */
    private void importModFolder(Uri uri) {
        String root = loadSavedRoot();
        String src = treeUriToPath(uri);
        if (root == null || src == null) { toast("Folder not supported"); return; }
        File srcDir = new File(src);
        if (!srcDir.isDirectory()) { toast("Not a folder: " + src); return; }
        File dest = new File(new File(root, "Mods"), srcDir.getName());
        int files = 0, skipped = 0;
        java.util.ArrayDeque<File[]> todo = new java.util.ArrayDeque<>();
        todo.push(new File[]{ srcDir, dest });
        while (!todo.isEmpty()) {
            File[] pair = todo.pop();
            File from = pair[0], to = pair[1];
            if (!to.exists() && !to.mkdirs() && !to.isDirectory()) continue;
            File[] list = from.listFiles();
            if (list == null) continue;
            for (File f : list) {
                File t = new File(to, f.getName());
                if (f.isDirectory()) todo.push(new File[]{ f, t });
                else if (t.exists()) skipped++;   /* never overwrite */
                else {
                    try {
                        java.nio.file.Files.copy(f.toPath(), t.toPath());
                        files++;
                    } catch (Exception e) {
                        skipped++;
                    }
                }
            }
        }
        showPage("Import mod", "Mod imported: " + files + " files" + (skipped > 0 ? ", " + skipped + " skipped" : "")
                + "\n-> " + dest.getPath(), null, null,
                new Row("Import another", this::requestModFolder, 0xFFFFFFFF),
                new Row("Back to game", null, 0xFF9A9AA6));
    }

    /** Extract a mod zip under <game root>/Mods/<zip name>; never overwrite an existing file. */
    private void importModZip(Uri uri) {
        String root = loadSavedRoot();
        if (root == null) { toast("No game folder"); return; }
        String name = "mod";
        try {
            android.database.Cursor c = getContentResolver().query(uri, null, null, null, null);
            if (c != null) {
                int i = c.getColumnIndex(android.provider.OpenableColumns.DISPLAY_NAME);
                if (i >= 0 && c.moveToFirst()) name = c.getString(i);
                c.close();
            }
        } catch (Exception ignored) {}
        if (name.toLowerCase().endsWith(".zip")) name = name.substring(0, name.length() - 4);
        name = name.replaceAll("[^A-Za-z0-9._ -]", "_");
        File dest = new File(new File(root, "Mods"), name);
        if (!dest.mkdirs() && !dest.isDirectory()) { toast("Cannot create " + dest); return; }

        int files = 0, skipped = 0;
        String err = null;
        try (java.util.zip.ZipInputStream zin = new java.util.zip.ZipInputStream(getContentResolver().openInputStream(uri))) {
            java.util.zip.ZipEntry e;
            byte[] buf = new byte[65536];
            while ((e = zin.getNextEntry()) != null) {
                String en = e.getName().replace('\\', '/');
                if (en.contains("..") || en.startsWith("/")) { skipped++; continue; }
                File out = new File(dest, en);
                if (e.isDirectory()) { out.mkdirs(); continue; }
                if (out.exists()) { skipped++; continue; }   /* never overwrite */
                File parent = out.getParentFile();
                if (parent != null) parent.mkdirs();
                try (FileOutputStream fos = new FileOutputStream(out)) {
                    int n;
                    while ((n = zin.read(buf)) > 0) fos.write(buf, 0, n);
                }
                files++;
            }
        } catch (Exception e) {
            err = e.getMessage();
            Log.e(TAG, "mod import failed", e);
        }
        final String msg = "Mod imported: " + files + " files" + (skipped > 0 ? ", " + skipped + " skipped (existing or unsafe)" : "")
                + "\n-> " + dest.getPath() + (err != null ? "\nError: " + err : "");
        showPage("Import mod", msg, null, null,
                new Row("Import another", this::requestModZip, 0xFFFFFFFF),
                new Row("Back to game", null, 0xFF9A9AA6));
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
        showReadyPage(path, true);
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
