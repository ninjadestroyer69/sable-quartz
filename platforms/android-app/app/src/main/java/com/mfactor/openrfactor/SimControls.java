package com.mfactor.openrfactor;

import android.app.Activity;
import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.hardware.Sensor;
import android.hardware.SensorEvent;
import android.hardware.SensorEventListener;
import android.hardware.SensorManager;
import android.view.HapticFeedbackConstants;
import android.view.MotionEvent;
import android.view.Surface;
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
    private static final float BUTTON_SIZE_STEP = 0.1f;
    private static final int SC_RIGHT = 79, SC_LEFT = 80, SC_DOWN = 81, SC_UP = 82;
    private static final int SC_LCTRL = 224, SC_LSHIFT = 225;

    private static final int WHITE = 0xFFFFFFFF, ORANGE = 0xFFE8611C, GREEN = 0xFF35D07F,
            RED = 0xFFFF4D4D, PANEL = 0x80101216, EDGE = 0x55FFFFFF;

    private final Activity act;
    private final Input in;
    private final FrameLayout root;
    private final FrameLayout container;
    private final SharedPreferences prefs;
    private boolean edit;
    private boolean resize_mode = false;
    private Control resizing_control = null;
    private float button_size = 1.0f;
    private View menuBtn;
    private View sizePlusBtn;
    private View sizeMinusBtn;
    private View wheelBtn;
    private View leftBtn;
    private View rightBtn;
    private SensorManager sensorManager;
    private Sensor gyroSensor;
    private boolean gyroListening;
    private static SimControls sInstance;

    private SimControls(Activity a, Input i) {
        act = a;
        in = i;
        root = (FrameLayout) a.getWindow().getDecorView();
        container = new FrameLayout(a);
        container.setClickable(false);
        container.setFocusable(false);
        container.setVisibility(View.GONE);
        prefs = a.getSharedPreferences("pref_sim_layout", Context.MODE_PRIVATE);
        sInstance = this;
    }

    static void add(Activity a, Input i) {
        new SimControls(a, i).build();
    }

    static void setRaceMode(boolean racing) {
        if (sInstance == null || sInstance.container == null) return;
        int v = racing ? View.VISIBLE : View.GONE;
        if (sInstance.container.getVisibility() != v) sInstance.container.setVisibility(v);
        if (sInstance.menuBtn != null) sInstance.menuBtn.setVisibility(View.VISIBLE);
        if (sInstance.sizePlusBtn != null) sInstance.sizePlusBtn.setVisibility((racing && sInstance.edit) ? View.VISIBLE : View.GONE);
        if (sInstance.sizeMinusBtn != null) sInstance.sizeMinusBtn.setVisibility((racing && sInstance.edit) ? View.VISIBLE : View.GONE);
        sInstance.applySteerMode();
    }

    private float dp(float v) {
        return v * act.getResources().getDisplayMetrics().density;
    }

    private int steerMode() {
        if (!prefs.contains("steer_mode")) {
            return prefs.getBoolean("slider", false) ? 1 : 0;
        }
        return Math.max(0, Math.min(2, prefs.getInt("steer_mode", 0)));
    }
    private void setSteerMode(int m) {
        prefs.edit().putInt("steer_mode", m).putBoolean("slider", m == 1).apply();
    }
    private float gyroSensitivity() {
        return prefs.getFloat("gyro_sens", 1.0f);
    }
    private final SensorEventListener gyroListener = new SensorEventListener() {
        @Override public void onSensorChanged(SensorEvent event) {
            if (steerMode() != 2) return;
            float angleDeg;
            int type = event.sensor.getType();
            int rotation = Surface.ROTATION_0;
            try { rotation = act.getWindowManager().getDefaultDisplay().getRotation(); } catch (Exception ignored) {}
            if ((type == Sensor.TYPE_GAME_ROTATION_VECTOR || type == Sensor.TYPE_ROTATION_VECTOR)
                    && event.values.length >= 3) {
                float[] R = new float[9];
                SensorManager.getRotationMatrixFromVector(R, event.values);
                float[] remap = new float[9];
                int axisX = SensorManager.AXIS_X, axisY = SensorManager.AXIS_Y;
                switch (rotation) {
                    case Surface.ROTATION_90:  axisX = SensorManager.AXIS_Y; axisY = SensorManager.AXIS_MINUS_X; break;
                    case Surface.ROTATION_180: axisX = SensorManager.AXIS_MINUS_X; axisY = SensorManager.AXIS_MINUS_Y; break;
                    case Surface.ROTATION_270: axisX = SensorManager.AXIS_MINUS_Y; axisY = SensorManager.AXIS_X; break;
                    default: break;
                }
                SensorManager.remapCoordinateSystem(R, axisX, axisY, remap);
                float[] ori = new float[3];
                SensorManager.getOrientation(remap, ori);
                angleDeg = (float) Math.toDegrees(ori[2]); /* roll = steering tilt */
            } else {
                float gx = event.values.length > 0 ? event.values[0] : 0f;
                float gy = event.values.length > 1 ? event.values[1] : 0f;
                float gz = event.values.length > 2 ? event.values[2] : 9.8f;
                switch (rotation) {
                    case Surface.ROTATION_90:  angleDeg = (float) Math.toDegrees(Math.atan2(-gy, Math.abs(gz))); break;
                    case Surface.ROTATION_180: angleDeg = (float) Math.toDegrees(Math.atan2(-gx, Math.abs(gz))); break;
                    case Surface.ROTATION_270: angleDeg = (float) Math.toDegrees(Math.atan2(gy, Math.abs(gz))); break;
                    default: angleDeg = (float) Math.toDegrees(Math.atan2(gx, Math.abs(gz))); break;
                }
            }
            float norm = (angleDeg / 25.0f) * gyroSensitivity();
            if (Math.abs(norm) < 0.04f) norm = 0f;
            if (norm > 1f) norm = 1f;
            if (norm < -1f) norm = -1f;
            in.steer(norm);
        }
        @Override public void onAccuracyChanged(Sensor sensor, int accuracy) { }
    };
    private void ensureGyroSensor() {
        if (sensorManager != null) return;
        sensorManager = (SensorManager) act.getSystemService(Context.SENSOR_SERVICE);
        if (sensorManager == null) return;
        gyroSensor = sensorManager.getDefaultSensor(Sensor.TYPE_GAME_ROTATION_VECTOR);
        if (gyroSensor == null) gyroSensor = sensorManager.getDefaultSensor(Sensor.TYPE_GRAVITY);
        if (gyroSensor == null) gyroSensor = sensorManager.getDefaultSensor(Sensor.TYPE_ACCELEROMETER);
    }
    private void updateGyroListening() {
        ensureGyroSensor();
        boolean want = (steerMode() == 2) && container.getVisibility() == View.VISIBLE;
        if (want && !gyroListening && sensorManager != null && gyroSensor != null) {
            sensorManager.registerListener(gyroListener, gyroSensor, SensorManager.SENSOR_DELAY_GAME);
            gyroListening = true;
        } else if ((!want || gyroSensor == null) && gyroListening && sensorManager != null) {
            sensorManager.unregisterListener(gyroListener);
            gyroListening = false;
            in.steer(0f);
        }
    }
    private void applySteerMode() {
        int m = steerMode();
        if (wheelBtn != null) wheelBtn.setVisibility(m == 2 ? View.GONE : View.VISIBLE);
        if (leftBtn != null) leftBtn.setVisibility(m == 2 ? View.GONE : View.VISIBLE);
        if (rightBtn != null) rightBtn.setVisibility(m == 2 ? View.GONE : View.VISIBLE);
        updateGyroListening();
    }

    private void build() {
        root.addView(container, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));
        /* x, y are fractions of the free space, so nothing can start off screen */
        wheelBtn = place(new Wheel(), "wheel", 190, 190, 0.02f, 0.97f);
        place(new Pedal("BRAKE", SC_DOWN, RED, 2), "brake", 88, 132, 0.87f, 0.97f);
        place(new Pedal("GAS", SC_UP, GREEN, 1), "gas", 80, 168, 0.99f, 0.97f);
        place(new Btn("\u2212", 230 /*SDL_SCANCODE_RALT -> DIK_RMENU default Shift Down*/, ORANGE, null), "down", 84, 60, 0.02f, 0.60f);
        place(new Btn("+", 226 /*SDL_SCANCODE_LALT -> DIK_LMENU default Shift Up*/, ORANGE, null), "up", 84, 60, 0.99f, 0.60f);
        place(new Look(), "look", 96, 96, 0.99f, 0.30f);

        place(new Btn("PAUSE", SC_ESCAPE, WHITE, null), "pause", 76, 40, 0.30f, 0.14f);
        place(new Btn("CAMERA", SC_BACKSPACE, WHITE, null), "cam", 76, 40, 0.40f, 0.14f);
        place(new Btn("OK", SC_RETURN, GREEN, null), "ok", 60, 40, 0.49f, 0.14f);
        leftBtn = place(new Btn("\u25c0", SC_LEFT, WHITE, null), "left", 48, 40, 0.57f, 0.14f);
        rightBtn = place(new Btn("\u25b6", SC_RIGHT, WHITE, null), "right", 48, 40, 0.63f, 0.14f);

        place(new Btn("MENU", 0, WHITE, in::menu), "menu", 64, 36, 0.01f, 0.22f);
        final Btn sizePlus = new Btn("SIZE+", 0, ORANGE, () -> { button_size = Math.min(3.0f, button_size + BUTTON_SIZE_STEP); applyButtonSize(); toast("Button size: " + String.format("%.1f", button_size)); });
        final Btn sizeMinus = new Btn("SIZE-", 0, ORANGE, () -> { button_size = Math.max(0.5f, button_size - BUTTON_SIZE_STEP); applyButtonSize(); toast("Button size: " + String.format("%.1f", button_size)); });
        sizePlusBtn = sizePlus;
        sizeMinusBtn = sizeMinus;
        place(sizePlus, "size_plus", 56, 36, 0.01f, 0.50f);
        place(sizeMinus, "size_minus", 56, 36, 0.01f, 0.58f);
        sizePlus.setVisibility(View.GONE);
        sizeMinus.setVisibility(View.GONE);
        place(new Btn("EDIT", 0, ORANGE, () -> {
            edit = !edit;
            sizePlus.setVisibility(edit ? View.VISIBLE : View.GONE);
            sizeMinus.setVisibility(edit ? View.VISIBLE : View.GONE);
            toast(edit ? "Drag controls. Tap EDIT to save" : "Layout saved");
        }), "edit", 64, 36, 0.01f, 0.38f);
        place(new Btn("STEER", 0, WHITE, () -> {
            int m = (steerMode() + 1) % 3;
            setSteerMode(m);
            applySteerMode();
            for (int k = 0; k < container.getChildCount(); k++) container.getChildAt(k).invalidate();
            toast(m == 2 ? "Gyro steering" : m == 1 ? "Buttons steering" : "Wheel steering");
        }), "mode", 64, 36, 0.01f, 0.46f);
        applySteerMode();
    }

    private Control place(final Control c, String name, int w, int h, float fx, float fy) {
        c.name = name;
        c.baseW = w;
        c.baseH = h;
        FrameLayout target = "menu".equals(name) ? root : container;
        target.addView(c, new FrameLayout.LayoutParams((int) dp(w * ("menu".equals(name) ? 1.0f : button_size)), (int) dp(h * ("menu".equals(name) ? 1.0f : button_size))));
        c.fx = prefs.getFloat(name + "_x", fx);
        c.fy = prefs.getFloat(name + "_y", fy);
        target.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) -> c.reposition());
        c.post(c::reposition);
        if ("menu".equals(name)) menuBtn = c;
        return c;
    }

    private void applyButtonSize() {
        for (int k = 0; k < container.getChildCount(); k++) {
            View v = container.getChildAt(k);
            if (v instanceof Control) {
                Control c = (Control)v;
                if ("menu".equals(c.name)) continue;
                FrameLayout.LayoutParams lp = (FrameLayout.LayoutParams)c.getLayoutParams();
                lp.width = (int)dp(c.baseW * button_size);
                lp.height = (int)dp(c.baseH * button_size);
                c.setLayoutParams(lp);
                c.post(c::reposition);
            }
        }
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
        int baseW, baseH;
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

    private float get_button_size(String control_name) {
        return prefs.getFloat(control_name + "_size", 1.0f);
}
}
