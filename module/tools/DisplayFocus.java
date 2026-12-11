import android.os.IBinder;
import java.lang.reflect.Field;

/**
 * Resolves or invokes Android's IActivityTaskManager.focusTopTask(int displayId)
 * by name so the helper can move input focus between the top (0) and lower (1)
 * panels without hardcoding binder transaction numbers.
 *
 * Usage:
 *   DisplayFocus tx             -- print TRANSACTION_focusTopTask and exit 0
 *   DisplayFocus focus <0|1>    -- invoke focusTopTask(displayId) directly
 *
 * Exit status: 0 on success, 2 for a bad request, 3 when the platform service
 * or interface changed and cannot be reached safely.
 */
public final class DisplayFocus {

    private static final String INTERFACE = "android.app.IActivityTaskManager";

    private DisplayFocus() {}

    public static void main(String[] args) {
        try {
            System.exit(run(args));
        } catch (ReflectiveOperationException | RuntimeException error) {
            System.err.println("could not reach activity_task focusTopTask: " + error);
            System.exit(3);
        }
    }

    private static int run(String[] args) throws ReflectiveOperationException {
        if (args.length == 1 && "tx".equals(args[0])) {
            Class<?> stub = Class.forName(INTERFACE + "$Stub");
            Field field = stub.getDeclaredField("TRANSACTION_focusTopTask");
            field.setAccessible(true);
            int code = field.getInt(null);
            if (code <= 0) {
                return 3;
            }
            System.out.println(code);
            return 0;
        }

        if (args.length == 2 && "focus".equals(args[0])) {
            int displayId;
            if ("0".equals(args[1])) {
                displayId = 0;
            } else if ("1".equals(args[1])) {
                displayId = 1;
            } else {
                System.err.println("usage: DisplayFocus focus <0|1>");
                return 2;
            }

            Class<?> serviceManager = Class.forName("android.os.ServiceManager");
            IBinder binder = (IBinder) serviceManager.getMethod("getService", String.class)
                    .invoke(null, "activity_task");
            if (binder == null) {
                System.err.println("activity_task service is not running yet");
                return 3;
            }

            Class<?> stub = Class.forName(INTERFACE + "$Stub");
            Object manager = stub.getMethod("asInterface", IBinder.class).invoke(null, binder);
            Class<?> aidl = Class.forName(INTERFACE);
            aidl.getMethod("focusTopTask", int.class).invoke(manager, displayId);
            return 0;
        }

        System.err.println("usage: DisplayFocus tx | focus <0|1>");
        return 2;
    }
}
