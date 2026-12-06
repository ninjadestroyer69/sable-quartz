# Keep SDL/engine JNI surface minimal; no obfuscation for debug bootstrap.
-keep class org.libsdl.** { *; }
-keep class com.mfactor.openrfactor.** { *; }
