package org.openttd.android;

import android.content.Context;
import android.content.pm.ActivityInfo;
import android.content.res.AssetManager;
import android.hardware.input.InputManager;
import android.os.Bundle;
import android.util.Log;
import android.view.InputDevice;

import org.libsdl.app.SDLActivity;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

/**
 * SDL activity for OpenTTD.
 *
 * The APK contains a small, read-only distribution under assets/openttd.
 * OpenTTD expects ordinary files for its data scanning, so copy that tree to
 * application-private storage before SDL starts its native thread. Savegames,
 * configuration and downloaded content also live in that private directory.
 */
public final class MainActivity extends SDLActivity {
    private static final String TAG = "OpenTTD/Android";
    private static final String ASSET_ROOT = "openttd";
    /* 15 = first 15.3 package; replaces resources copied by 17.0 builds. */
    private static final int DATA_VERSION = 15;

    private File dataDir;
    private InputManager inputManager;
    private boolean mouseConnected;

    private final InputManager.InputDeviceListener inputDeviceListener =
            new InputManager.InputDeviceListener() {
                @Override
                public void onInputDeviceAdded(int deviceId) {
                    updateMouseConnected();
                }

                @Override
                public void onInputDeviceRemoved(int deviceId) {
                    updateMouseConnected();
                }

                @Override
                public void onInputDeviceChanged(int deviceId) {
                    updateMouseConnected();
                }
            };

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        // Keep this in sync with HOME/PERSONAL_DIR in unix_main.cpp.
        // This build uses ~/.openttd (WITH_PERSONAL_DIR, not XDG).
        dataDir = new File(getFilesDir(), ".openttd");
        Log.i(TAG, "Preparing game data in " + dataDir);
        try {
            prepareGameData();
            Log.i(TAG, "Game data ready");
        } catch (IOException e) {
            Log.e(TAG, "Failed to prepare game data", e);
        }
        super.onCreate(savedInstanceState);

        inputManager = (InputManager) getSystemService(Context.INPUT_SERVICE);
        if (inputManager != null) {
            inputManager.registerInputDeviceListener(inputDeviceListener, null);
            updateMouseConnected();
        }
    }

    @Override
    protected void onDestroy() {
        if (inputManager != null) {
            inputManager.unregisterInputDeviceListener(inputDeviceListener);
            inputManager = null;
        }
        super.onDestroy();
    }

    private void updateMouseConnected() {
        if (inputManager == null) return;

        boolean connected = false;
        for (int deviceId : inputManager.getInputDeviceIds()) {
            InputDevice device = inputManager.getInputDevice(deviceId);
            if (device == null) continue;

            int sources = device.getSources();
            if ((sources & InputDevice.SOURCE_MOUSE) == InputDevice.SOURCE_MOUSE ||
                    (sources & InputDevice.SOURCE_MOUSE_RELATIVE) == InputDevice.SOURCE_MOUSE_RELATIVE) {
                connected = true;
                break;
            }
        }

        if (connected != mouseConnected) {
            mouseConnected = connected;
            Log.i(TAG, "Physical mouse " + (connected ? "connected" : "disconnected"));
        }
        try {
            nativeSetMouseConnected(connected);
        } catch (UnsatisfiedLinkError e) {
            Log.w(TAG, "Native mouse mode unavailable", e);
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        /* Devices may have been connected or removed while the activity was stopped. */
        updateMouseConnected();
    }

    @Override
    protected void onPause() {
        super.onPause();
        // Android may stop or kill the process without ever letting the game
        // reach its normal shutdown path, which is the only place upstream
        // writes openttd.cfg. Persist the settings while we still can.
        if (dataDir != null) {
            try {
                nativeSaveConfig();
            } catch (UnsatisfiedLinkError e) {
                Log.w(TAG, "Native config save unavailable", e);
            }
        }
    }

    @Override
    public void setOrientationBis(int w, int h, boolean resizable, String hint) {
        // OpenTTD's desktop-style UI is designed for a landscape viewport.
        setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
    }

    @Override
    protected String[] getLibraries() {
        return new String[]{"SDL2", "main"};
    }

    /** Writes openttd.cfg from the native side; see onPause(). */
    private static native void nativeSaveConfig();

    /** Switches between finger gestures and SDL's physical-mouse handling. */
    private static native void nativeSetMouseConnected(boolean connected);

    @Override
    protected String[] getArguments() {
        // With an explicit config file, OpenTTD treats its parent as the
        // working directory and keeps all user data beside it.
        java.util.List<String> args = new java.util.ArrayList<>();
        args.add("-c");
        args.add(new File(dataDir, "openttd.cfg").getAbsolutePath());

        String extra = getIntent().getStringExtra("openttd_args");
        if (extra == null || extra.trim().isEmpty()) {
            extra = readLaunchArguments();
        }
        if (extra != null && !extra.trim().isEmpty()) {
            for (String arg : extra.trim().split("\\s+")) args.add(arg);
        }
        return args.toArray(new String[0]);
    }

    /** Read extra startup arguments, used for debugging on devices without a keyboard. */
    private String readLaunchArguments() {
        File file = new File(dataDir, "launch-args.txt");
        if (!file.isFile()) return null;
        try (java.io.FileInputStream in = new java.io.FileInputStream(file)) {
            byte[] buffer = new byte[512];
            int count = in.read(buffer);
            return count <= 0 ? null : new String(buffer, 0, count, "UTF-8");
        } catch (IOException e) {
            return null;
        }
    }

    private void prepareGameData() throws IOException {
        if (!dataDir.isDirectory() && !dataDir.mkdirs()) {
            throw new IOException("Cannot create " + dataDir);
        }

        File versionFile = new File(dataDir, ".android-data-version");
        boolean current = versionFile.isFile() && readVersion(versionFile) == DATA_VERSION;
        if (!current) {
            // 17.0 shipped these compatibility scripts, but 15.3 does not.
            // Remove only the known obsolete files; user-installed AI/GS
            // scripts in the same directories must be preserved.
            for (String directory : new String[]{"ai", "game"}) {
                for (String name : new String[]{"compat_15.nut", "compat_16.nut"}) {
                    deleteIfExists(new File(new File(dataDir, directory), name));
                }
            }
            copyAssetTree(ASSET_ROOT, dataDir);
            writeVersion(versionFile);
        }
    }

    private static void deleteIfExists(File file) throws IOException {
        if (file.isFile() && !file.delete()) {
            throw new IOException("Cannot delete " + file);
        }
    }

    private static int readVersion(File file) {
        try (java.io.FileInputStream in = new java.io.FileInputStream(file)) {
            byte[] buffer = new byte[16];
            int count = in.read(buffer);
            if (count <= 0) return -1;
            return Integer.parseInt(new String(buffer, 0, count).trim());
        } catch (IOException | NumberFormatException e) {
            return -1;
        }
    }

    private static void writeVersion(File file) throws IOException {
        try (FileOutputStream out = new FileOutputStream(file)) {
            out.write(Integer.toString(DATA_VERSION).getBytes("UTF-8"));
        }
    }

    private void copyAssetTree(String assetPath, File outputDir) throws IOException {
        AssetManager assets = getAssets();
        String[] children = assets.list(assetPath);
        if (children == null) return;

        if (children.length == 0) {
            copyAssetFile(assetPath, outputDir);
            return;
        }

        if (!outputDir.isDirectory() && !outputDir.mkdirs()) {
            throw new IOException("Cannot create " + outputDir);
        }
        for (String child : children) {
            String childAsset = assetPath + "/" + child;
            String[] grandchildren = assets.list(childAsset);
            if (grandchildren != null && grandchildren.length > 0) {
                copyAssetTree(childAsset, new File(outputDir, child));
            } else {
                copyAssetFile(childAsset, new File(outputDir, child));
            }
        }
    }

    private void copyAssetFile(String assetPath, File outputFile) throws IOException {
        File parent = outputFile.getParentFile();
        if (parent != null && !parent.isDirectory() && !parent.mkdirs()) {
            throw new IOException("Cannot create " + parent);
        }

        File tempFile = new File(outputFile.getPath() + ".tmp");
        try (InputStream in = getAssets().open(assetPath);
             OutputStream out = new FileOutputStream(tempFile)) {
            byte[] buffer = new byte[64 * 1024];
            int read;
            while ((read = in.read(buffer)) != -1) {
                out.write(buffer, 0, read);
            }
        }
        if (!tempFile.renameTo(outputFile)) {
            throw new IOException("Cannot rename " + tempFile + " to " + outputFile);
        }
    }
}
