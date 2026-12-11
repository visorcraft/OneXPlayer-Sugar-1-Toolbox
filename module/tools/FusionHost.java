import android.graphics.Rect;
import android.graphics.SurfaceTexture;
import android.hardware.display.VirtualDisplayConfig;
import android.opengl.EGL14;
import android.opengl.EGLConfig;
import android.opengl.EGLContext;
import android.opengl.EGLDisplay;
import android.opengl.EGLSurface;
import android.opengl.GLES11Ext;
import android.opengl.GLES20;
import android.os.Binder;
import android.os.IBinder;
import android.view.Display;
import android.view.InputDevice;
import android.view.InputEvent;
import android.view.MotionEvent;
import android.view.Surface;

import java.io.BufferedInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.lang.reflect.Constructor;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.FloatBuffer;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/**
 * The fusion host: a long-lived root process that owns the whole picture.
 *
 * Only root may create a virtual display another app can be launched on, and
 * only root may put a layer on a physical panel. So this process creates the
 * display on a surface of its own, draws that canvas onto both panels with
 * the right crop, and injects the touch the app forwards from them. Nothing
 * crosses a process boundary except commands, which is why the app needs no
 * surface of its own.
 *
 * It has to stay alive: the display dies with the process that holds its
 * callback. It exits when its input closes, so a helper that goes away takes
 * the display and both layers with it.
 *
 * Protocol on stdin, one reply per command on stdout:
 *   start <canvasW>,<canvasH>,<dpi>,<stack>:<width>[,<stack>:<width>] <package>
 *   touch <action>,<actionIndex>,<count>,<id:x:y:pressure:tool>[,...]
 *   stop
 */
public final class FusionHost {

    private static final int MAX_PANELS = 2;

    private static int canvasWidth;
    private static int canvasHeight;
    private static int densityDpi;
    private static String packageName;
    private static int[] panelStacks = new int[MAX_PANELS];
    private static int[] panelWidths = new int[MAX_PANELS];
    private static int panelCount;

    private static Object displayManager;
    private static Object displayCallback;
    private static Method releaseDisplay;
    private static int displayId = -1;

    private static Object[] panelControls = new Object[MAX_PANELS];
    private static Surface[] panelSurfaces = new Surface[MAX_PANELS];
    private static EGLSurface[] panelEgl = new EGLSurface[MAX_PANELS];
    private static volatile boolean panelsVisible = true;

    private static EGLDisplay eglDisplay = EGL14.EGL_NO_DISPLAY;
    private static EGLSurface scratchSurface = EGL14.EGL_NO_SURFACE;
    private static EGLContext eglContext = EGL14.EGL_NO_CONTEXT;
    private static EGLConfig eglConfig;
    private static int program;
    private static int textureId;
    private static int aPosition;
    private static int aTexCoord;
    private static int uTexMatrix;
    private static int uTexture;
    private static SurfaceTexture canvasTexture;
    private static Surface canvasSurface;
    private static FloatBuffer positions;
    private static FloatBuffer coords;

    private static Object inputManager;
    private static Method inject;
    private static Method setDisplayId;
    private static long downTime;

    private static final CountDownLatch canvasReady = new CountDownLatch(1);
    private static final CountDownLatch displayReady = new CountDownLatch(1);
    private static volatile boolean running = true;
    private static volatile String failure;

    private FusionHost() {}

    public static void main(String[] args) {
        try {
            run();
        } catch (Throwable t) {
            reply("ERR " + t);
        } finally {
            running = false;
            releaseEverything();
        }
    }

    private static void run() throws Exception {
        BufferedInputStream in = new BufferedInputStream(System.in);
        String line = readLine(in);
        if (line == null) return;

        String[] parts = line.split(" ");
        if (parts.length != 3 || !parts[0].equals("start")) {
            reply("ERR expected: start <geometry> <package>");
            return;
        }
        if (!parseGeometry(parts[1])) {
            reply("ERR geometry must be width,height,dpi,stack:width[,stack:width]");
            return;
        }
        packageName = parts[2];

        Thread renderer = new Thread(new Runnable() {
            public void run() {
                renderLoop();
            }
        }, "fusion-render");
        renderer.setDaemon(true);
        renderer.start();

        if (!canvasReady.await(5, TimeUnit.SECONDS) || failure != null) {
            reply("ERR could not prepare the canvas: " + (failure == null ? "timeout" : failure));
            return;
        }

        if (!createDisplay()) return;
        displayReady.countDown();

        while ((line = readLine(in)) != null) {
            if (line.equals("stop")) {
                reply("OK");
                return;
            }
            if (line.startsWith("touch ")) {
                String error = injectTouch(line.substring("touch ".length()));
                reply(error == null ? "OK" : "ERR " + error);
                continue;
            }
            if (line.startsWith("panels ")) {
                String error = setPanels(line.substring("panels ".length()));
                reply(error == null ? "OK" : "ERR " + error);
                continue;
            }
            if (line.equals("ping")) {
                reply("OK " + displayId);
                continue;
            }
            reply("ERR unknown command");
        }
    }

    private static boolean parseGeometry(String csv) {
        try {
            String[] fields = csv.split(",");
            if (fields.length < 4 || fields.length > 3 + MAX_PANELS) return false;
            canvasWidth = Integer.parseInt(fields[0]);
            canvasHeight = Integer.parseInt(fields[1]);
            densityDpi = Integer.parseInt(fields[2]);
            panelCount = fields.length - 3;
            for (int i = 0; i < panelCount; i++) {
                String[] panel = fields[3 + i].split(":");
                if (panel.length != 2) return false;
                panelStacks[i] = Integer.parseInt(panel[0]);
                panelWidths[i] = Integer.parseInt(panel[1]);
                if (panelWidths[i] < 1 || panelWidths[i] > canvasWidth) return false;
            }
            return canvasWidth > 0 && canvasHeight > 0 && densityDpi > 0;
        } catch (Throwable t) {
            return false;
        }
    }

    private static boolean createDisplay() throws Exception {
        Class<?> serviceManager = Class.forName("android.os.ServiceManager");
        IBinder binder = (IBinder) serviceManager.getMethod("getService", String.class)
                .invoke(null, "display");
        if (binder == null) {
            reply("ERR no display service");
            return false;
        }
        Class<?> idmClass = Class.forName("android.hardware.display.IDisplayManager");
        displayManager = Class.forName("android.hardware.display.IDisplayManager$Stub")
                .getMethod("asInterface", IBinder.class).invoke(null, binder);

        Method create = null;
        Method power = null;
        for (Method m : idmClass.getMethods()) {
            Class<?>[] p = m.getParameterTypes();
            if (m.getName().equals("createVirtualDisplay") && p.length == 4
                    && p[0] == VirtualDisplayConfig.class) create = m;
            if (m.getName().equals("requestDisplayPower") && p.length == 2) power = m;
            if (m.getName().equals("releaseVirtualDisplay") && p.length == 1) releaseDisplay = m;
        }
        if (create == null || power == null || releaseDisplay == null) {
            reply("ERR this platform does not offer the display calls fusion needs");
            return false;
        }

        displayCallback = displayCallback();
        VirtualDisplayConfig config = new VirtualDisplayConfig.Builder(
                "fusion", canvasWidth, canvasHeight, densityDpi)
                .setFlags(1 /* VIRTUAL_DISPLAY_FLAG_PUBLIC */)
                .setSurface(canvasSurface)
                .setDefaultBrightness(1.0f)
                .build();

        Object created = create.invoke(displayManager, config, displayCallback, null, packageName);
        if (!(created instanceof Integer) || (Integer) created < 0) {
            reply("ERR the display service refused the display");
            return false;
        }
        displayId = (Integer) created;

        Object powered = power.invoke(displayManager, displayId, Display.STATE_ON);
        if (powered instanceof Boolean && !((Boolean) powered)) {
            reply("ERR could not power the display on");
            return false;
        }

        String injection = prepareInjection();
        if (injection != null) {
            reply("ERR touch injection is not available: " + injection);
            return false;
        }

        reply("OK " + displayId);
        return true;
    }

    private static void renderLoop() {
        try {
            initEgl();
            initGl();
            canvasTexture = new SurfaceTexture(textureId);
            canvasTexture.setDefaultBufferSize(canvasWidth, canvasHeight);
            canvasSurface = new Surface(canvasTexture);
            canvasReady.countDown();

            if (!displayReady.await(10, TimeUnit.SECONDS)) {
                failure = "the display never became ready";
                return;
            }
            if (!createPanels()) {
                failure = "could not put a layer on a panel";
                return;
            }

            float[] matrix = new float[16];
            while (running) {
                EGLSurface first = panelEgl[0];
                if (first == EGL14.EGL_NO_SURFACE) break;
                if (!EGL14.eglMakeCurrent(eglDisplay, first, first, eglContext)) {
                    Thread.sleep(16);
                    continue;
                }
                canvasTexture.updateTexImage();
                canvasTexture.getTransformMatrix(matrix);

                int offset = 0;
                for (int i = 0; i < panelCount; i++) {
                    EGLSurface target = panelEgl[i];
                    if (target == EGL14.EGL_NO_SURFACE) continue;
                    if (target != first) {
                        EGL14.eglMakeCurrent(eglDisplay, target, target, eglContext);
                    }
                    GLES20.glViewport(0, 0, panelWidths[i], canvasHeight);
                    draw(offset, panelWidths[i], matrix);
                    EGL14.eglSwapBuffers(eglDisplay, target);
                    offset += panelWidths[i];
                }
                Thread.sleep(16);
            }
        } catch (Throwable t) {
            failure = t.toString();
            canvasReady.countDown();
        }
    }

    /** A layer per panel, on that panel's layer stack, filling the panel. */
    private static boolean createPanels() throws Exception {
        Class<?> controlClass = Class.forName("android.view.SurfaceControl");
        Class<?> builderClass = Class.forName("android.view.SurfaceControl$Builder");
        Class<?> transactionClass = Class.forName("android.view.SurfaceControl$Transaction");
        Constructor<Surface> surfaceConstructor = Surface.class.getDeclaredConstructor(controlClass);
        surfaceConstructor.setAccessible(true);

        // The layer covers the window that catches the touch, and the input
        // dispatcher drops a touch whose target is hidden behind an untrusted
        // layer. Without this the picture is perfect and the touch does nothing.
        Method trustedOverlay;
        try {
            trustedOverlay = transactionClass.getMethod("setTrustedOverlay", controlClass, boolean.class);
        } catch (NoSuchMethodException e) {
            failure = "this platform cannot mark a layer as a trusted overlay";
            return false;
        }

        int offset = 0;
        for (int i = 0; i < panelCount; i++) {
            Object builder = builderClass.getDeclaredConstructor().newInstance();
            builderClass.getMethod("setName", String.class).invoke(builder, "fusion-panel-" + i);
            builderClass.getMethod("setBufferSize", int.class, int.class)
                    .invoke(builder, panelWidths[i], canvasHeight);
            builderClass.getMethod("setHidden", boolean.class).invoke(builder, false);
            Object control = builderClass.getMethod("build").invoke(builder);
            Surface surface = surfaceConstructor.newInstance(control);

            Object transaction = transactionClass.getDeclaredConstructor().newInstance();
            transactionClass.getMethod("setLayerStack", controlClass, int.class)
                    .invoke(transaction, control, panelStacks[i]);
            transactionClass.getMethod("setGeometry", controlClass, Rect.class, Rect.class, int.class)
                    .invoke(transaction, control,
                            new Rect(0, 0, panelWidths[i], canvasHeight),
                            new Rect(0, 0, panelWidths[i], canvasHeight), 0);
            transactionClass.getMethod("setLayer", controlClass, int.class)
                    .invoke(transaction, control, Integer.MAX_VALUE);
            trustedOverlay.invoke(transaction, control, true);
            transactionClass.getMethod(panelsVisible ? "show" : "hide", controlClass)
                    .invoke(transaction, control);
            transactionClass.getMethod("apply").invoke(transaction);

            panelControls[i] = control;
            panelSurfaces[i] = surface;
            panelEgl[i] = EGL14.eglCreateWindowSurface(eglDisplay, eglConfig, surface,
                    new int[]{EGL14.EGL_NONE}, 0);
            if (panelEgl[i] == EGL14.EGL_NO_SURFACE) return false;
            offset += panelWidths[i];
        }
        return true;
    }

    /**
     * Hides or shows both panel layers. The picture is a root layer drawn
     * over the app's own windows, so a window the user has to read needs it
     * out of the way first. The layers may not exist yet, in which case the
     * choice is remembered and applied when they are built.
     */
    private static String setPanels(String arg) {
        if (arg.equals("0")) {
            panelsVisible = false;
        } else if (arg.equals("1")) {
            panelsVisible = true;
        } else {
            return "panels needs 0 or 1";
        }
        if (panelCount == 0) return null;

        try {
            Class<?> controlClass = Class.forName("android.view.SurfaceControl");
            Class<?> transactionClass = Class.forName("android.view.SurfaceControl$Transaction");
            Object transaction = transactionClass.getDeclaredConstructor().newInstance();
            Method visibility = transactionClass.getMethod(
                    panelsVisible ? "show" : "hide", controlClass);
            for (int i = 0; i < panelCount; i++) {
                if (panelControls[i] != null) visibility.invoke(transaction, panelControls[i]);
            }
            transactionClass.getMethod("apply").invoke(transaction);
            return null;
        } catch (Throwable t) {
            return "could not change the panel layers: " + t;
        }
    }

    private static void draw(int offsetX, int width, float[] matrix) {
        float left = offsetX / (float) canvasWidth;
        float right = (offsetX + width) / (float) canvasWidth;

        GLES20.glUseProgram(program);
        GLES20.glActiveTexture(GLES20.GL_TEXTURE0);
        GLES20.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, textureId);
        GLES20.glUniform1i(uTexture, 0);
        GLES20.glUniformMatrix4fv(uTexMatrix, 1, false, matrix, 0);

        positions.position(0);
        GLES20.glEnableVertexAttribArray(aPosition);
        GLES20.glVertexAttribPointer(aPosition, 2, GLES20.GL_FLOAT, false, 0, positions);

        coords.position(0);
        // The SurfaceTexture matrix already turns the image upright, so v runs
        // with y: v=0 at the bottom of the panel, v=1 at the top. Flipping
        // these as well turns the whole picture upside down, which is how the
        // first capture came out.
        coords.put(new float[]{left, 0f, right, 0f, left, 1f, right, 1f});
        coords.position(0);
        GLES20.glEnableVertexAttribArray(aTexCoord);
        GLES20.glVertexAttribPointer(aTexCoord, 2, GLES20.GL_FLOAT, false, 0, coords);

        GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4);
        GLES20.glDisableVertexAttribArray(aPosition);
        GLES20.glDisableVertexAttribArray(aTexCoord);
    }

    private static void initEgl() {
        eglDisplay = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY);
        if (eglDisplay == EGL14.EGL_NO_DISPLAY) throw new IllegalStateException("no EGL display");
        int[] version = new int[2];
        if (!EGL14.eglInitialize(eglDisplay, version, 0, version, 1)) {
            throw new IllegalStateException("EGL would not initialise");
        }
        int[] attributes = {
            EGL14.EGL_RED_SIZE, 8, EGL14.EGL_GREEN_SIZE, 8, EGL14.EGL_BLUE_SIZE, 8,
            EGL14.EGL_ALPHA_SIZE, 8, EGL14.EGL_RENDERABLE_TYPE, EGL14.EGL_OPENGL_ES2_BIT,
            EGL14.EGL_SURFACE_TYPE, EGL14.EGL_WINDOW_BIT | EGL14.EGL_PBUFFER_BIT, EGL14.EGL_NONE,
        };
        EGLConfig[] configs = new EGLConfig[1];
        int[] count = new int[1];
        if (!EGL14.eglChooseConfig(eglDisplay, attributes, 0, configs, 0, 1, count, 0)
                || count[0] < 1 || configs[0] == null) {
            throw new IllegalStateException("no EGL config for a window surface");
        }
        eglConfig = configs[0];
        int[] contextAttributes = {EGL14.EGL_CONTEXT_CLIENT_VERSION, 2, EGL14.EGL_NONE};
        eglContext = EGL14.eglCreateContext(eglDisplay, eglConfig, EGL14.EGL_NO_CONTEXT,
                contextAttributes, 0);
        if (eglContext == EGL14.EGL_NO_CONTEXT) throw new IllegalStateException("no EGL context");

        // The shaders are compiled next and the panels do not exist yet, so a
        // one-pixel surface makes the context current. Without it every GL call
        // below fails with an empty log, which is how this was found.
        int[] scratchAttributes = {EGL14.EGL_WIDTH, 1, EGL14.EGL_HEIGHT, 1, EGL14.EGL_NONE};
        scratchSurface = EGL14.eglCreatePbufferSurface(eglDisplay, eglConfig, scratchAttributes, 0);
        if (scratchSurface == EGL14.EGL_NO_SURFACE) {
            throw new IllegalStateException("no EGL scratch surface");
        }
        if (!EGL14.eglMakeCurrent(eglDisplay, scratchSurface, scratchSurface, eglContext)) {
            throw new IllegalStateException("could not make the EGL context current");
        }
    }

    private static void initGl() {
        program = link(VERTEX_SHADER, FRAGMENT_SHADER);
        aPosition = GLES20.glGetAttribLocation(program, "aPosition");
        aTexCoord = GLES20.glGetAttribLocation(program, "aTexCoord");
        uTexMatrix = GLES20.glGetUniformLocation(program, "uTexMatrix");
        uTexture = GLES20.glGetUniformLocation(program, "sTexture");

        int[] textures = new int[1];
        GLES20.glGenTextures(1, textures, 0);
        textureId = textures[0];
        GLES20.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, textureId);
        GLES20.glTexParameterf(GLES11Ext.GL_TEXTURE_EXTERNAL_OES,
                GLES20.GL_TEXTURE_MIN_FILTER, (float) GLES20.GL_LINEAR);
        GLES20.glTexParameterf(GLES11Ext.GL_TEXTURE_EXTERNAL_OES,
                GLES20.GL_TEXTURE_MAG_FILTER, (float) GLES20.GL_LINEAR);
        GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES,
                GLES20.GL_TEXTURE_WRAP_S, GLES20.GL_CLAMP_TO_EDGE);
        GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES,
                GLES20.GL_TEXTURE_WRAP_T, GLES20.GL_CLAMP_TO_EDGE);

        positions = floats(new float[]{-1f, -1f, 1f, -1f, -1f, 1f, 1f, 1f});
        coords = floats(new float[8]);
    }

    /**
     * Fails closed, and says why: an event that cannot be told which display it
     * is for would land on the panel the user is looking at instead of the
     * canvas. Returns null when injection is ready.
     */
    private static String prepareInjection() {
        try {
            // This process is not exempt from the hidden-API list, and a build
            // may hide any of the calls below. Exempting everything keeps the
            // host working when it does; it is best effort because the calls
            // may be reachable without it.
            try {
                Class<?> vmRuntime = Class.forName("dalvik.system.VMRuntime");
                vmRuntime.getMethod("setHiddenApiExemptions", String[].class).invoke(
                        vmRuntime.getMethod("getRuntime").invoke(null),
                        (Object) new String[]{"L"});
            } catch (Throwable ignored) {
                // not fatal on its own
            }

            inputManager = inputManager();
            if (inputManager == null) return "no input manager";

            for (Method m : inputManager.getClass().getMethods()) {
                Class<?>[] p = m.getParameterTypes();
                if (m.getName().equals("injectInputEvent") && p.length == 2
                        && p[0] == InputEvent.class && p[1] == int.class) {
                    inject = m;
                    break;
                }
            }
            if (inject == null) return "no injectInputEvent(InputEvent,int)";
            inject.setAccessible(true);

            setDisplayId = InputEvent.class.getMethod("setDisplayId", int.class);
            setDisplayId.setAccessible(true);
            return null;
        } catch (Throwable t) {
            return "unexpected: " + t;
        }
    }

    /**
     * The global comes first because InputManager.getInstance() throws on a
     * process the system server never set up, which is exactly this one. The
     * manager is only a fallback for a build without the global.
     */
    private static Object inputManager() {
        String[] names = {
            "android.hardware.input.InputManagerGlobal",
            "android.hardware.input.InputManager",
        };
        for (String name : names) {
            try {
                Object instance = Class.forName(name).getMethod("getInstance").invoke(null);
                if (instance != null) return instance;
            } catch (Throwable ignored) {
                // try the next one
            }
        }
        return null;
    }

    private static String injectTouch(String csv) {
        try {
            String[] head = csv.split(",");
            if (head.length < 4) return "malformed touch";
            int action = Integer.parseInt(head[0]);
            int actionIndex = Integer.parseInt(head[1]);
            int count = Integer.parseInt(head[2]);
            if (count < 1 || count > 10 || head.length != 3 + count) return "malformed touch";
            if (actionIndex < 0 || actionIndex >= count) return "malformed touch";

            MotionEvent.PointerProperties[] properties = new MotionEvent.PointerProperties[count];
            MotionEvent.PointerCoords[] coords = new MotionEvent.PointerCoords[count];
            for (int i = 0; i < count; i++) {
                String[] fields = head[3 + i].split(":");
                if (fields.length != 5) return "malformed touch";
                properties[i] = pointerProperties(Integer.parseInt(fields[0]));
                coords[i] = pointerCoords(
                        Float.parseFloat(fields[1]),
                        Float.parseFloat(fields[2]),
                        Float.parseFloat(fields[3]));
            }

            long now = android.os.SystemClock.uptimeMillis();
            if (action == MotionEvent.ACTION_DOWN || downTime == 0) downTime = now;
            int fullAction = action;
            if (action == MotionEvent.ACTION_POINTER_DOWN || action == MotionEvent.ACTION_POINTER_UP) {
                fullAction = action | (actionIndex << MotionEvent.ACTION_POINTER_INDEX_SHIFT);
            }

            MotionEvent event = MotionEvent.obtain(downTime, now, fullAction, count, properties,
                    coords, 0, 0, 1f, 1f, -1, 0, InputDevice.SOURCE_TOUCHSCREEN, 0);
            setDisplayId.invoke(event, displayId);
            Object accepted = inject.invoke(inputManager, event, 0 /* ASYNC */);
            event.recycle();

            boolean ok = !(accepted instanceof Boolean) || (Boolean) accepted;
            if (!ok) return "the input service refused the event";
            if ((action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) && count == 1) {
                downTime = 0;
            }
            return null;
        } catch (Throwable t) {
            return "could not inject: " + t;
        }
    }

    private static MotionEvent.PointerProperties pointerProperties(int id) {
        MotionEvent.PointerProperties p = new MotionEvent.PointerProperties();
        p.id = id;
        p.toolType = MotionEvent.TOOL_TYPE_FINGER;
        return p;
    }

    private static MotionEvent.PointerCoords pointerCoords(float x, float y, float pressure) {
        MotionEvent.PointerCoords c = new MotionEvent.PointerCoords();
        c.x = x;
        c.y = y;
        c.pressure = pressure;
        c.size = 1f;
        return c;
    }

    private static Object displayCallback() throws Exception {
        Class<?> callbackClass = Class.forName("android.hardware.display.IVirtualDisplayCallback");
        final IBinder token = new Binder();
        return Proxy.newProxyInstance(callbackClass.getClassLoader(), new Class[]{callbackClass},
                new InvocationHandler() {
                    public Object invoke(Object proxy, Method method, Object[] args) {
                        String name = method.getName();
                        if (name.equals("asBinder")) return token;
                        Class<?> r = method.getReturnType();
                        if (r == boolean.class) return Boolean.FALSE;
                        if (r == int.class) return Integer.valueOf(0);
                        if (r == long.class) return Long.valueOf(0L);
                        return null;
                    }
                });
    }

    private static void releaseEverything() {
        if (releaseDisplay != null && displayManager != null && displayCallback != null) {
            try {
                releaseDisplay.invoke(displayManager, displayCallback);
            } catch (Throwable ignored) {
                // the display dies with this process either way
            }
        }
        for (int i = 0; i < MAX_PANELS; i++) {
            if (panelEgl[i] != null && panelEgl[i] != EGL14.EGL_NO_SURFACE) {
                EGL14.eglDestroySurface(eglDisplay, panelEgl[i]);
            }
            if (panelSurfaces[i] != null) panelSurfaces[i].release();
        }
        if (scratchSurface != EGL14.EGL_NO_SURFACE) {
            EGL14.eglDestroySurface(eglDisplay, scratchSurface);
            scratchSurface = EGL14.EGL_NO_SURFACE;
        }
        if (canvasTexture != null) canvasTexture.release();
        if (canvasSurface != null) canvasSurface.release();
        if (eglContext != EGL14.EGL_NO_CONTEXT) EGL14.eglDestroyContext(eglDisplay, eglContext);
        if (eglDisplay != EGL14.EGL_NO_DISPLAY) EGL14.eglTerminate(eglDisplay);
    }

    private static int link(String vertex, String fragment) {
        int vs = compile(GLES20.GL_VERTEX_SHADER, vertex);
        int fs = compile(GLES20.GL_FRAGMENT_SHADER, fragment);
        int p = GLES20.glCreateProgram();
        GLES20.glAttachShader(p, vs);
        GLES20.glAttachShader(p, fs);
        GLES20.glLinkProgram(p);
        int[] status = new int[1];
        GLES20.glGetProgramiv(p, GLES20.GL_LINK_STATUS, status, 0);
        if (status[0] == 0) {
            throw new IllegalStateException("could not link: " + GLES20.glGetProgramInfoLog(p));
        }
        return p;
    }

    private static int compile(int type, String source) {
        int shader = GLES20.glCreateShader(type);
        GLES20.glShaderSource(shader, source);
        GLES20.glCompileShader(shader);
        int[] status = new int[1];
        GLES20.glGetShaderiv(shader, GLES20.GL_COMPILE_STATUS, status, 0);
        if (status[0] == 0) {
            throw new IllegalStateException("could not compile: " + GLES20.glGetShaderInfoLog(shader));
        }
        return shader;
    }

    private static FloatBuffer floats(float[] values) {
        FloatBuffer buffer = ByteBuffer.allocateDirect(values.length * 4)
                .order(ByteOrder.nativeOrder()).asFloatBuffer();
        buffer.put(values);
        buffer.position(0);
        return buffer;
    }

    private static void reply(String line) {
        System.out.println(line);
        System.out.flush();
    }

    private static String readLine(InputStream in) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        int b;
        while ((b = in.read()) != -1) {
            if (b == '\n') return new String(out.toByteArray(), "UTF-8");
            out.write(b);
            if (out.size() > 8192) throw new IOException("line too long");
        }
        return null;
    }

    private static final String VERTEX_SHADER =
            "uniform mat4 uTexMatrix;\n"
            + "attribute vec4 aPosition;\n"
            + "attribute vec4 aTexCoord;\n"
            + "varying vec2 vTexCoord;\n"
            + "void main() {\n"
            + "  gl_Position = aPosition;\n"
            + "  vTexCoord = (uTexMatrix * aTexCoord).xy;\n"
            + "}\n";

    private static final String FRAGMENT_SHADER =
            "#extension GL_OES_EGL_image_external : require\n"
            + "precision mediump float;\n"
            + "varying vec2 vTexCoord;\n"
            + "uniform samplerExternalOES sTexture;\n"
            + "void main() {\n"
            + "  gl_FragColor = texture2D(sTexture, vTexCoord);\n"
            + "}\n";
}
