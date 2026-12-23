package at.hearing.amp;

final class Engine {
    static { System.loadLibrary("hearing"); }
    static native int start(int micId, int outId);
    static native void stop();
    static native void muteOwn(boolean on);
    static native void voiceNet(boolean on);
    static native boolean healthy();
    static native String status();
    static native void record(boolean hiss, int seconds);
    static native void moving(boolean on);
    static native void save(String path);
}
