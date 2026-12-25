package com.mfactor.openrfactor;

import android.app.Activity;
import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.view.HapticFeedbackConstants;
import android.view.MotionEvent;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.Toast;

import java.io.File;
import java.io.FileOutputStream;

/** Sim-racing touch layout: wheel (or slider), pedals, shift paddles and a top bar. */
final class SimControls {
    interface Input {
        void key(int scancode, boolean down);
        void steer(float v);
        void look(float x, float y);
        void axis(int axis, float value);
        void menu();
    }

    private static final int SC_RETURN = 40, SC_ESCAPE = 41, SC_BACKSPACE = 42;
    private static final int SC_RIGHT = 79, SC_LEFT = 80, SC_DOWN = 81, SC_UP = 82;
    private static final int SC_LCTRL = 224, SC_LSHIFT = 225;

    private static final int WHITE = 0xFFFFFFFF, ORANGE = 0xFFE8611C, GREEN = 0xFF35D07F,
            RED = 0xFFFF4D4D, PANEL = 0x80101216, EDGE = 0x55FFFFFF;

    private final Activity act;
    private final Input in;
    private final FrameLayout root;
    private final SharedPreferences prefs;
    private boolean edit;

    private SimControls(Activity a, Input i) {
        act = a;
        in = i;
        root = (FrameLayout) a.getWindow().getDecorView();
        prefs = a.getSharedPreferences("pref_sim_layout", Context.MODE_PRIVATE);
    }

    static void add(Activity a, Input i) {
        new SimControls(a, i).build();
    }

    private float dp(float v) {
        return v * act.getResources().getDisplayMetrics().density;
    }

    private void build() {
        /* x, y are fractions of the free space, so nothing can start off screen */
        place(new Wheel(), "wheel", 250, 250, 0.02f, 0.97f);
        place(new Pedal("BRAKE", SC_DOWN, RED, 2), "brake", 120, 160, 0.87f, 0.97f);
        place(new Pedal("GAS", SC_UP, GREEN, 1), "gas", 100, 190, 0.99f, 0.97f);
        place(new Btn("\u2212", 230 /*SDL_SCANCODE_RALT -> DIK_RMENU default Shift Down*/, ORANGE, null), "down", 84, 60, 0.02f, 0.60f);
        place(new Btn("+", 226 /*SDL_SCANCODE_LALT -> DIK_LMENU default Shift Up*/, ORANGE, null), "up", 84, 60, 0.99f, 0.60f);
        place(new Look(), "look", 96, 96, 0.99f, 0.30f);

        place(new Btn("PAUSE", SC_ESCAPE, WHITE, null), "pause", 90, 55, 0.30f, 0.14f);
        place(new Btn("CAMERA", SC_BACKSPACE, WHITE, null), "cam", 90, 55, 0.40f, 0.14f);
        place(new Btn("OK", SC_RETURN, GREEN, null), "ok", 60, 40, 0.49f, 0.14f);
        place(new Btn("\u25c0", SC_LEFT, WHITE, null), "left", 48, 40, 0.57f, 0.14f);
        place(new Btn("\u25b6", SC_RIGHT, WHITE, null), "right", 48, 40, 0.63f, 0.14f);

        place(new Btn("MENU", 0, WHITE, in::menu), "menu", 64, 36, 0.01f, 0.22f);
        place(new Btn("SHOT", 0, WHITE, this::shot), "shot", 64, 36, 0.01f, 0.30f);
        place(new Btn("EDIT", 0, ORANGE, () -> {
            edit = !edit;
            toast(edit ? "Drag the controls, then tap EDIT again" : "Layout saved");
        }), "edit", 64, 36, 0.01f, 0.38f);
        place(new Btn("STEER", 0, WHITE, () -> {
            boolean slider = !prefs.getBoolean("slider", false);
            prefs.edit().putBoolean("slider", slider).apply();
            for (int k = 0; k < root.getChildCount(); k++) root.getChildAt(k).invalidate();
            toast(slider ? "Slider steering" : "Wheel steering");
        }), "mode", 64, 36, 0.01f, 0.46f);
    }

    private void place(final Control c, String name, int w, int h, float fx, float fy) {
        c.name = name;
        root.addView(c, new FrameLayout.LayoutParams((int) dp(w), (int) dp(h)));
        c.fx = prefs.getFloat(name + "_x", fx);
        c.fy = prefs.getFloat(name + "_y", fy);
        root.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) -> c.reposition());
        c.post(c::reposition);
    }

    private void shot() {
        try {
            File req = new File(act.getFilesDir(), ".openrfactor/shot_request");
            req.getParentFile().mkdirs();
            new FileOutputStream(req).close();
            toast("Screenshot -> Download/MFactor-shot-*.tga");
        } catch (Exception e) {
            toast("Screenshot failed");
        }
    }

    private void toast(String s) {
        Toast.makeText(act, s, Toast.LENGTH_SHORT).show();
    }

    /** Common drawing, dragging in edit mode, and position saving. */
    private abstract class Control extends View {
        final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        String name;
        float fx, fy;
        private float grabX, grabY;

        Control() {
            super(act);
            p.setTypeface(Typeface.DEFAULT_BOLD);
            p.setTextAlign(Paint.Align.CENTER);
        }

        void reposition() {
            if (root.getWidth() <= 0 || getWidth() <= 0) return;
            setX(fx * (root.getWidth() - getWidth()));
            setY(fy * (root.getHeight() - getHeight()));
        }

        abstract boolean touch(MotionEvent e);

        @Override
        public boolean onTouchEvent(MotionEvent e) {
            if (!edit || "edit".equals(name)) return touch(e);
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) {
                grabX = e.getRawX() - getX();
                grabY = e.getRawY() - getY();
            } else if (a == MotionEvent.ACTION_MOVE) {
                float maxX = root.getWidth() - getWidth(), maxY = root.getHeight() - getHeight();
                setX(Math.max(0, Math.min(maxX, e.getRawX() - grabX)));
                setY(Math.max(0, Math.min(maxY, e.getRawY() - grabY)));
                fx = maxX > 0 ? getX() / maxX : 0;
                fy = maxY > 0 ? getY() / maxY : 0;
            } else if (a == MotionEvent.ACTION_UP) {
                prefs.edit().putFloat(name + "_x", fx).putFloat(name + "_y", fy).apply();
            }
            return true;
        }

        void box(Canvas c, int fill, int stroke, float radius) {
            RectF r = new RectF(dp(2), dp(2), getWidth() - dp(2), getHeight() - dp(2));
            p.setStyle(Paint.Style.FILL);
            p.setColor(fill);
            c.drawRoundRect(r, dp(radius), dp(radius), p);
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(dp(2));
            p.setColor(stroke);
            c.drawRoundRect(r, dp(radius), dp(radius), p);
        }

        void text(Canvas c, String s, float x, float y, float size, int color) {
            p.setStyle(Paint.Style.FILL);
            p.setColor(color);
            p.setTextSize(dp(size));
            c.drawText(s, x, y - (p.ascent() + p.descent()) / 2f, p);
        }
    }

    private class Btn extends Control {
        private final String label;
        private final int sc, accent;
        private final Runnable action;
        private boolean down;

        Btn(String label, int sc, int accent, Runnable action) {
            this.label = label;
            this.sc = sc;
            this.accent = accent;
            this.action = action;
        }

        @Override
        protected void onDraw(Canvas c) {
            box(c, down ? accent : PANEL, down ? accent : (accent & 0x00FFFFFF) | 0x77000000, 12);
            float size = label.length() > 2 ? 11 : 22;
            text(c, label, getWidth() / 2f, getHeight() / 2f, size, down ? 0xFF101216 : WHITE);
        }

        @Override
        boolean touch(MotionEvent e) {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) {
                down = true;
                performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY);
                if (action == null) in.key(sc, true);
            } else if (a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_CANCEL) {
                down = false;
                if (action == null) in.key(sc, false);
                else if (a == MotionEvent.ACTION_UP) action.run();
            }
            invalidate();
            return true;
        }
    }

    private class Pedal extends Control {
        private final String label;
        private final int sc, accent, axisId;
        private boolean down;
        private float pressure;

        Pedal(String label, int sc, int accent) {
            this(label, sc, accent, -1);
        }
        Pedal(String label, int sc, int accent, int axisId) {
            this.label = label;
            this.sc = sc;
            this.accent = accent;
            this.axisId = axisId;
        }

        @Override
        protected void onDraw(Canvas c) {
            box(c, down ? (accent & 0x00FFFFFF) | 0xAA000000 : PANEL, down ? accent : EDGE, 18);
            if (pressure > 0.01f) {
                float h = (getHeight() - dp(4)) * pressure;
                Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
                fill.setStyle(Paint.Style.FILL);
                fill.setColor((accent & 0x00FFFFFF) | 0x55000000);
                RectF r = new RectF(dp(2), getHeight() - dp(2) - h, getWidth() - dp(2), getHeight() - dp(2));
                c.drawRoundRect(r, dp(16), dp(16), fill);
            }
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(dp(5));
            p.setColor(down ? 0xCCFFFFFF : 0x44FFFFFF);
            for (int k = 1; k <= 5; k++) {
                float y = getHeight() * (0.08f + k * 0.11f);
                c.drawLine(getWidth() * 0.2f, y, getWidth() * 0.8f, y, p);
            }
            text(c, label, getWidth() / 2f, getHeight() * 0.86f, 14, WHITE);
        }

        @Override
        boolean touch(MotionEvent e) {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_MOVE) {
                float y = e.getY();
                pressure = 1.0f - (y / Math.max(1f, (float) getHeight()));
                if (pressure < 0f) pressure = 0f;
                if (pressure > 1f) pressure = 1f;
                boolean now = pressure > 0.05f;
                if (now && !down) performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY);
                down = now;
                in.key(sc, down);
                if (axisId >= 0) in.axis(axisId, pressure);
            } else if (a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_CANCEL) {
                pressure = 0f;
                down = false;
                in.key(sc, false);
                if (axisId >= 0) in.axis(axisId, 0f);
            }
            invalidate();
            return true;
        }
    }

    /** A wheel turned by dragging round it (110 degrees to full lock), or a slider. */
    private class Wheel extends Control {
        private float value, lastAngle, turned;

        private float angle(MotionEvent e) {
            return (float) Math.toDegrees(Math.atan2(e.getY() - getHeight() / 2f, e.getX() - getWidth() / 2f));
        }

        @Override
        protected void onDraw(Canvas c) {
            float cx = getWidth() / 2f, cy = getHeight() / 2f, r = Math.min(cx, cy) - dp(14);
            if (prefs.getBoolean("slider", false)) {
                RectF track = new RectF(dp(8), cy - dp(26), getWidth() - dp(8), cy + dp(26));
                p.setStyle(Paint.Style.FILL);
                p.setColor(PANEL);
                c.drawRoundRect(track, dp(26), dp(26), p);
                p.setColor(EDGE);
                c.drawRect(cx - dp(1), cy - dp(18), cx + dp(1), cy + dp(18), p);
                p.setColor(ORANGE);
                c.drawCircle(cx + value * (cx - dp(34)), cy, dp(24), p);
                return;
            }
            c.save();
            c.rotate(value * 110f, cx, cy);
            p.setStyle(Paint.Style.FILL);
            p.setColor(0x44101216);
            c.drawCircle(cx, cy, r, p);
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(dp(20));
            p.setColor(0xCC15171C);
            c.drawCircle(cx, cy, r, p);
            p.setStrokeWidth(dp(2));
            p.setColor(EDGE);
            c.drawCircle(cx, cy, r + dp(10), p);
            p.setStrokeWidth(dp(20));
            p.setColor(ORANGE);
            c.drawArc(new RectF(cx - r, cy - r, cx + r, cy + r), 263, 14, false, p);
            p.setStrokeWidth(dp(12));
            p.setColor(0xCC2A2D35);
            Path spokes = new Path();
            spokes.moveTo(cx - r, cy);
            spokes.lineTo(cx + r, cy);
            spokes.moveTo(cx, cy);
            spokes.lineTo(cx, cy + r);
            c.drawPath(spokes, p);
            p.setStyle(Paint.Style.FILL);
            p.setColor(0xFF15171C);
            c.drawCircle(cx, cy, r * 0.3f, p);
            text(c, "MF", cx, cy, 16, ORANGE);
            c.restore();
        }

        @Override
        boolean touch(MotionEvent e) {
            int a = e.getActionMasked();
            boolean slider = prefs.getBoolean("slider", false);
            if (a == MotionEvent.ACTION_DOWN) {
                lastAngle = angle(e);
                turned = 0;
            }
            if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_MOVE) {
                if (slider) {
                    float cx = getWidth() / 2f;
                    value = (e.getX() - cx) / (cx - dp(34));
                } else {
                    float now = angle(e), d = now - lastAngle;
                    if (d > 180) d -= 360;
                    if (d < -180) d += 360;
                    lastAngle = now;
                    turned = Math.max(-110f, Math.min(110f, turned + d));
                    value = turned / 110f;
                }
                value = Math.max(-1f, Math.min(1f, value));
            } else if (a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_CANCEL) {
                value = 0;
            }
            in.steer(value);
            invalidate();
            return true;
        }
    }

    private class Look extends Control {
        private float x, y;

        @Override
        protected void onDraw(Canvas c) {
            float cx = getWidth() / 2f, cy = getHeight() / 2f, r = Math.min(cx, cy) - dp(4);
            p.setStyle(Paint.Style.FILL);
            p.setColor(0x44101216);
            c.drawCircle(cx, cy, r, p);
            p.setColor(0x88FFFFFF);
            c.drawCircle(cx + x * r * 0.6f, cy + y * r * 0.6f, r * 0.3f, p);
            text(c, "LOOK", cx, cy + r * 0.7f, 10, WHITE);
        }

        @Override
        boolean touch(MotionEvent e) {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_MOVE) {
                x = Math.max(-1f, Math.min(1f, (e.getX() / getWidth()) * 2 - 1));
                y = Math.max(-1f, Math.min(1f, (e.getY() / getHeight()) * 2 - 1));
            } else {
                x = y = 0;
            }
            in.look(x, y);
            invalidate();
            return true;
        }
    }
}

    /* In-game button resizing feature */
    private boolean resize_mode = false;
    private Control resizing_control = null;
    private static final float SIZE_STEP = 0.1f;

    /* Add preferences for button sizes */
    private static final String KEY_SIZE = "_size";

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        if (!edit || "edit".equals(name)) return touch(e);

        if (resize_mode && resizing_control != null) {
            /* In resize mode: tap + drag to adjust size */
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) {
                /* Start resizing - remember original size */
                resizing_control.original_w = dp(resizing_control.getWidth());
                resizing_control.original_h = dp(resizing_control.getHeight());
            } else if (a == MotionEvent.ACTION_MOVE && resizing_control.original_w > 0) {
                /* Adjust size based on drag distance */
                float new_w = resizing_control.original_w + (e.getRawX() - resizing_control.grabX) * 0.5f;
                float new_h = resizing_control.original_h + (e.getRawY() - resizing_control.grabY) * 0.5f;
                /* Clamp to reasonable sizes */
                new_w = Math.max(40, Math.min(200, new_w));
                new_h = Math.max(40, Math.min(200, new_h));
                root.post(() -> {
                    FrameLayout.LayoutParams params = (FrameLayout.LayoutParams) resizing_control.getLayoutParams();
                    params.width = dp(new_w);
                    params.height = dp(new_h);
                    resizing_control.setLayoutParams(params);
                });
            } else if (a == MotionEvent.ACTION_UP) {
                /* Save new size to preferences */
                prefs.edit().putFloat(resizing_control.name + KEY_SIZE, dp(resizing_control.getWidth())).apply();
                resize_mode = false;
                resizing_control = null;
            }
            return true;
        }
        return super.onTouchEvent(e);
    }

    /* Add size preference retrieval */
    private float get_button_size(String control_name) {
        return prefs.getFloat(control_name + KEY_SIZE, 1.0f);
    }
