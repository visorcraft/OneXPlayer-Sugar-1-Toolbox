import android.os.IBinder;

/**
 * Enables or disables the controller's own mouse interface in Android.
 *
 * The gamepad hardware presents a second USB device that carries a keyboard,
 * a mouse and a few other interfaces. Nothing drives that mouse while the
 * controller is in gamepad mode, but Android registers it as a mouse all the
 * same, and Android draws a mouse cursor exactly while some mouse is enabled.
 * So with that interface enabled, the cursor the helper's virtual mouse
 * brought up stays on screen after mouse mode is switched off. Disabling the
 * interface leaves the virtual mouse as the only mouse, and the cursor then
 * exists exactly while mouse mode is on.
 *
 * Usage: MouseInterface disable | enable | state
 *
 * Exit status: 0 when the request was carried out (or, for state, reported),
 * 2 for a bad request, 3 when the input service is not running yet, and 4
 * when the controller's mouse interface is not there to be changed.
 *
 * Reached by name through the platform's own interface, so an Android update
 * that moves or renames it makes this fail rather than call something else.
 */
public final class MouseInterface {

    private static final String INTERFACE = "android.hardware.input.IInputManager";

    private MouseInterface() {}

    public static void main(String[] args) {
        try {
            System.exit(run(args.length > 0 ? args[0] : ""));
        } catch (ReflectiveOperationException | RuntimeException error) {
            System.out.println("could not reach the input service: " + error);
            System.exit(3);
        }
    }

    private static int run(String action)
            throws ReflectiveOperationException {
        if (!action.equals("disable") && !action.equals("enable") && !action.equals("state")) {
            System.out.println("usage: MouseInterface disable | enable | state");
            return 2;
        }

        Class<?> serviceManager = Class.forName("android.os.ServiceManager");
        IBinder binder = (IBinder) serviceManager.getMethod("getService", String.class)
                .invoke(null, "input");
        if (binder == null) {
            System.out.println("the input service is not running yet");
            return 3;
        }

        Class<?> stub = Class.forName(INTERFACE + "$Stub");
        Object manager = stub.getMethod("asInterface", IBinder.class).invoke(null, binder);
        Class<?> aidl = Class.forName(INTERFACE);
        int[] ids = (int[]) aidl.getMethod("getInputDeviceIds").invoke(manager);

        // The interface's name begins with "Gamepad" and ends with " Mouse",
        // with a stray combining character between them that is not worth
        // reproducing here. The helper's own mouse is named differently.
        int found = -1;
        Object controllerMouse = null;
        String foundName = "";
        int matches = 0;
        for (int id : ids) {
            Object device = aidl.getMethod("getInputDevice", int.class).invoke(manager, id);
            if (device == null) {
                continue;
            }
            String name = (String) device.getClass().getMethod("getName").invoke(device);
            if (name.startsWith("Gamepad") && name.endsWith(" Mouse")) {
                matches++;
                found = id;
                foundName = name;
                controllerMouse = device;
            }
        }

        if (matches != 1) {
            System.out.println("expected the controller's one mouse interface, found " + matches);
            return 4;
        }
        if (action.equals("state")) {
            Object enabled = controllerMouse.getClass().getMethod("isEnabled").invoke(controllerMouse);
            System.out.println("the controller's mouse interface " + foundName + " is "
                    + (Boolean.TRUE.equals(enabled) ? "enabled" : "disabled"));
            return 0;
        }

        String method = action.equals("disable") ? "disableInputDevice" : "enableInputDevice";
        aidl.getMethod(method, int.class).invoke(manager, found);
        System.out.println("controller mouse interface " + foundName + " " + action + "d");
        return 0;
    }
}
