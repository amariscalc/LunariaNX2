package probe;
public class Run {
    private static native long scale(long input);

    public static int evaluate(int x) {
        int result = 0;
        for (int i = 1; i <= x; ++i) result += i * i;
        return result;
    }

    public static long callNative() {
        return scale(0x0123456789abcdefL);
    }
    public static boolean loadLibraryProbe() {
        System.loadLibrary("nx2probe");
        System.loadLibrary("nx2probe");
        try {
            System.loadLibrary("nx2probe_missing");
            return false;
        } catch (UnsatisfiedLinkError expected) {
            return true;
        }
    }
}
