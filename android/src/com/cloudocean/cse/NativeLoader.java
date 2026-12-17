package com.cloudocean.cse;

/**
 * Minimal native activity wrapper for the CSE GLES technical demo.
 * The real application lives in libmain.so (raylib Android backend + CSE engine).
 */
public class NativeLoader extends android.app.NativeActivity {
    static {
        System.loadLibrary("main");
    }
}
