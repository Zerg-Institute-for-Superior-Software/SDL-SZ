/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Regression tests for the Java part of the HIDAPI code for Android. regress_android_java.py runs them. */

package org.libsdl.app;

import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothGatt;
import android.bluetooth.BluetoothGattCharacteristic;
import android.bluetooth.BluetoothManager;
import android.content.Context;
import android.content.Intent;
import android.hardware.usb.UsbDevice;
import android.hardware.usb.UsbDeviceConnection;
import android.hardware.usb.UsbManager;
import android.os.Handler;

import java.util.ArrayList;
import java.util.Arrays;

public class HIDRegression {
    private static final ArrayList<String> nativeCalls = new ArrayList<>();
    private static boolean failed;

    /* The native methods of HIDDeviceManager end up here */
    static void onNativeCall(String name, Object... arguments) {
        System.out.println(name + Arrays.deepToString(arguments));
        nativeCalls.add(name);
    }

    private static int countNativeCalls(String name) {
        int count = 0;
        for (String call : nativeCalls) {
            if (call.equals(name)) {
                ++count;
            }
        }
        return count;
    }

    private static void check(boolean condition, String what) {
        if (!condition) {
            System.out.println("check failed: " + what);
            failed = true;
        }
    }

    private static void checkEqual(Object value, Object expected, String what) {
        check(value.equals(expected), what + " is " + value + " instead of " + expected);
    }

    private static byte[] makeReport(int id, int length) {
        byte[] report = new byte[length];
        report[0] = (byte)id;
        for (int i = 1; i < length; i++) {
            report[i] = (byte)(i * 3);
        }
        return report;
    }

    /* What is sent to a Triton controller, where the characteristic stands for the report ID */
    private static byte[] withoutID(byte[] report) {
        return Arrays.copyOfRange(report, 1, report.length);
    }

    /* The first device gets the ID 0 */
    private static final int DEVICE = 0;

    private static Context context;

    private static final String TRITON = "Steam Ctrl 1234";
    private static final String STEAM_CONTROLLER = "SteamController";

    private static BluetoothDevice bluetoothDevice;
    private static BluetoothGatt gatt;
    private static BluetoothGattCharacteristic input;

    private static void addCharacteristic(String shortUUID) {
        gatt.service.characteristics.add(new BluetoothGattCharacteristic("100F6C" + shortUUID + "-1735-4313-B402-38567131E5F3"));
    }

    /* Starts SDL's Bluetooth support when there is a controller. It connects as soon as the clock moves. */
    private static HIDDeviceManager startBluetooth(String name) {
        gatt = new BluetoothGatt();
        if (name.equals(TRITON)) {
            addCharacteristic("7A"); // Input report 0x45
            addCharacteristic("34"); // Feature reports
            addCharacteristic("B5"); // Output report 0x80
            addCharacteristic("B7"); // Output report 0x82
        } else {
            addCharacteristic("33"); // Input reports
            addCharacteristic("34"); // Everything else
        }
        input = gatt.service.characteristics.get(0);

        bluetoothDevice = new BluetoothDevice(name, gatt);
        BluetoothManager bluetooth = new BluetoothManager();
        bluetooth.adapter.devices.add(bluetoothDevice);
        context = new Context();
        context.services.put(Context.BLUETOOTH_SERVICE, bluetooth);

        HIDDeviceManager manager = HIDDeviceManager.acquire(context);
        manager.initialize(false, true);
        gatt.connect();
        return manager;
    }

    private static UsbManager usb;
    private static UsbDevice usbDevice;

    /* Starts SDL's USB support when there is a controller */
    private static HIDDeviceManager startUSB() {
        usbDevice = new UsbDevice("/dev/bus/usb/001/002");
        usb = new UsbManager();
        usb.devices.put(usbDevice.getDeviceName(), usbDevice);
        context = new Context();
        context.services.put(Context.USB_SERVICE, usb);

        HIDDeviceManager manager = HIDDeviceManager.acquire(context);
        manager.initialize(true, false);
        return manager;
    }

    private static void checkWrites(byte[]... expected) {
        checkEqual(gatt.writes.size(), expected.length, "number of writes");
        for (int i = 0; i < Math.min(gatt.writes.size(), expected.length); i++) {
            checkEqual(Arrays.toString(gatt.writes.get(i)), Arrays.toString(expected[i]), "write " + i);
        }
        gatt.writes.clear();
    }

    /* The whole report has to be sent, not all but the last byte */
    private static void bleReportLength() {
        HIDDeviceManager manager = startBluetooth(TRITON);
        Handler.advance(2000);
        checkEqual(countNativeCalls("HIDDeviceConnected"), 1, "number of connected devices");

        for (int length : new int[] { 2, 4, 10 }) {
            byte[] report = makeReport(0x82, length);
            checkEqual(manager.writeReport(DEVICE, report, false), length, "result for an output report");
            Handler.advance(100);
            checkWrites(withoutID(report));
        }

        byte[] report = makeReport(1, 64);
        checkEqual(manager.writeReport(DEVICE, report, true), 64, "result for a feature report");
        Handler.advance(100);
        checkWrites(withoutID(report));
        HIDDeviceManager.release(manager);

        /* The first Steam Controller gets output reports with the ID */
        manager = startBluetooth(STEAM_CONTROLLER);
        Handler.advance(2000);
        gatt.writes.clear();

        checkEqual(manager.writeReport(DEVICE, report, false), 64, "result for an output report");
        Handler.advance(100);
        checkWrites(report);

        checkEqual(manager.writeReport(DEVICE, report, true), 64, "result for a feature report");
        Handler.advance(100);
        checkWrites(withoutID(report));
        HIDDeviceManager.release(manager);
    }

    /* The value of the request has the report type in the high byte and the report ID in the low byte */
    private static void usbReportID() {
        final int GET_REPORT = 0x01;
        final int SET_REPORT = 0x09;
        final int FEATURE_REPORT = 3;

        HIDDeviceManager manager = startUSB();
        check(manager.openDevice(DEVICE), "openDevice() works");

        for (int id : new int[] { 0x00, 0x01, 0x7f, 0x80, 0xf2, 0xff }) {
            /* Without report IDs, the 0 isn't sent */
            int length = (id == 0) ? 15 : 16;

            usb.connection.controlTransfers.clear();
            check(manager.readReport(DEVICE, makeReport(id, 16), true), "readReport() works");
            checkEqual(manager.writeReport(DEVICE, makeReport(id, 16), true), 16, "result for a feature report");

            int[][] expected = {
                { 0xa1, GET_REPORT, (FEATURE_REPORT << 8) | id, 0, length },
                { 0x21, SET_REPORT, (FEATURE_REPORT << 8) | id, 0, length }
            };
            checkEqual(Arrays.deepToString(usb.connection.controlTransfers.toArray()), Arrays.deepToString(expected), "requests for report " + id);
        }
        manager.closeDevice(DEVICE);
        HIDDeviceManager.release(manager);
    }

    /* Other applications can send an intent that has no device */
    private static void broadcastWithoutDevice() {
        final String ACTION_USB_PERMISSION = "org.libsdl.app.USB_PERMISSION";

        HIDDeviceManager manager = startUSB();
        usb.permission = false;
        check(!manager.openDevice(DEVICE), "openDevice() has to wait for the permission");
        checkEqual(countNativeCalls("HIDDeviceOpenPending"), 1, "number of pending devices");

        for (String action : new String[] { ACTION_USB_PERMISSION, UsbManager.ACTION_USB_DEVICE_ATTACHED, UsbManager.ACTION_USB_DEVICE_DETACHED }) {
            try {
                checkEqual(context.sendBroadcast(new Intent(action)), 1, "number of receivers");
            } catch (NullPointerException e) {
                e.printStackTrace(System.out);
                check(false, "no exception for " + action);
            }
        }
        checkEqual(countNativeCalls("HIDDeviceOpenResult"), 0, "number of answers");
        checkEqual(countNativeCalls("HIDDeviceConnected"), 1, "number of connected devices");
        checkEqual(countNativeCalls("HIDDeviceDisconnected"), 0, "number of disconnected devices");

        /* The real ones still work */
        usb.permission = true;
        context.sendBroadcast(new Intent(ACTION_USB_PERMISSION).putExtra(UsbManager.EXTRA_DEVICE, usbDevice).putExtra(UsbManager.EXTRA_PERMISSION_GRANTED, true));
        checkEqual(countNativeCalls("HIDDeviceOpenResult"), 1, "number of answers");
        checkEqual(manager.writeReport(DEVICE, makeReport(1, 16), true), 16, "result for a feature report");

        context.sendBroadcast(new Intent(UsbManager.ACTION_USB_DEVICE_DETACHED).putExtra(UsbManager.EXTRA_DEVICE, usbDevice));
        checkEqual(countNativeCalls("HIDDeviceDisconnected"), 1, "number of disconnected devices");
        context.sendBroadcast(new Intent(UsbManager.ACTION_USB_DEVICE_ATTACHED).putExtra(UsbManager.EXTRA_DEVICE, usbDevice));
        checkEqual(countNativeCalls("HIDDeviceConnected"), 2, "number of connected devices");
        HIDDeviceManager.release(manager);
    }

    /* The controller can be gone before SDL is done with the start */
    private static void bleEarlyDisconnect() {
        for (int i = 0; i < 2; i++) {
            nativeCalls.clear();

            HIDDeviceManager manager = startBluetooth(TRITON);
            gatt.lose = 1;
            Handler.advance(600);
            checkEqual(gatt.descriptorWrites, 1, "number of descriptor writes");
            if (i == 1) {
                gatt.sendInput(input, makeReport(1, 45));
                checkEqual(countNativeCalls("HIDDeviceInputReport"), 1, "number of input reports");
            }

            context.sendBroadcast(new Intent(BluetoothDevice.ACTION_ACL_DISCONNECTED).putExtra(BluetoothDevice.EXTRA_DEVICE, bluetoothDevice));
            checkEqual(countNativeCalls("HIDDeviceDisconnected"), 1, "number of disconnected devices");
            Handler.advance(10000);
            checkEqual(countNativeCalls("HIDDeviceConnected"), 0, "number of connected devices");
            HIDDeviceManager.release(manager);
        }
    }

    /* Amazon Fire TV devices may never answer the request for the input notifications */
    private static void bleLostAnswer() {
        for (int i = 0; i < 2; i++) {
            nativeCalls.clear();

            HIDDeviceManager manager = startBluetooth(TRITON);
            gatt.lose = 1;
            Handler.advance(600);
            if (i == 1) {
                /* The notifications are enabled anyway */
                gatt.sendInput(input, makeReport(1, 45));
            }
            Handler.advance(10000);
            checkEqual(gatt.descriptorWrites, (i == 1) ? 1 : 2, "number of descriptor writes");
            checkEqual(countNativeCalls("HIDDeviceConnected"), 1, "number of connected devices");

            byte[][] expected = new byte[3][];
            for (int j = 0; j < expected.length; j++) {
                byte[] report = makeReport(0x80, 3 + j);
                expected[j] = withoutID(report);
                checkEqual(manager.writeReport(DEVICE, report, false), report.length, "result for an output report");
            }
            Handler.advance(1000);
            checkWrites(expected);
            HIDDeviceManager.release(manager);
        }
    }

    /* The Bluetooth stack doesn't accept a request while it is busy, and doesn't call back for it */
    private static void bleRefusedRequest() {
        HIDDeviceManager manager = startBluetooth(TRITON);
        gatt.refuse = 2;
        Handler.advance(2000);
        checkEqual(countNativeCalls("HIDDeviceConnected"), 1, "number of connected devices");

        /* Nothing is lost, sent twice or sent in another order */
        byte[][] expected = new byte[5][];
        gatt.refuse = 3;
        for (int i = 0; i < expected.length; i++) {
            byte[] report = makeReport(0x80, 3 + i);
            expected[i] = withoutID(report);
            checkEqual(manager.writeReport(DEVICE, report, false), report.length, "result for an output report");
        }
        Handler.advance(2000);
        checkWrites(expected);

        gatt.refuse = 1;
        check(manager.readReport(DEVICE, makeReport(1, 64), true), "readReport() works");
        Handler.advance(2000);
        checkEqual(countNativeCalls("HIDDeviceReportResponse"), 1, "number of responses");

        /* A request that is never accepted doesn't stop the next ones */
        gatt.refuse = Integer.MAX_VALUE;
        manager.writeReport(DEVICE, makeReport(0x80, 10), false);
        Handler.advance(10000);
        gatt.refuse = 0;
        byte[] report = makeReport(0x82, 4);
        manager.writeReport(DEVICE, report, false);
        Handler.advance(2000);
        checkWrites(withoutID(report));
        HIDDeviceManager.release(manager);
    }

    /* If the answer for the input notifications takes long, SDL enables them again */
    private static void bleSlowAnswer() {
        for (String name : new String[] { TRITON, STEAM_CONTROLLER }) {
            nativeCalls.clear();

            HIDDeviceManager manager = startBluetooth(name);
            gatt.answerDelay = 700;
            Handler.advance(10000);
            checkEqual(gatt.descriptorWrites, 2, "number of descriptor writes");
            checkEqual(countNativeCalls("HIDDeviceConnected"), 1, "number of connected devices");

            gatt.writes.clear();
            byte[] report = makeReport(0x80, 10);
            checkEqual(manager.writeReport(DEVICE, report, false), 10, "result for an output report");
            Handler.advance(1000);
            checkWrites(name.equals(TRITON) ? withoutID(report) : report);
            HIDDeviceManager.release(manager);
        }
    }

    /* Closing a USB HID device must not block the caller on releaseInterface()/close() (avoids ANR
     * when SDL_joystick_lock is held), and failing open() with a missing input endpoint must only
     * release the claimed interface once (#53). */
    private static void usbCloseNonblockingAndSingleRelease() {
        /* Case 1: Normal open + close while releaseInterface() is stalled in the kernel */
        HIDDeviceManager manager = startUSB();
        check(manager.openDevice(DEVICE), "openDevice() works");

        java.util.concurrent.CountDownLatch entered = new java.util.concurrent.CountDownLatch(1);
        java.util.concurrent.CountDownLatch gate = new java.util.concurrent.CountDownLatch(1);
        java.util.concurrent.CountDownLatch done = new java.util.concurrent.CountDownLatch(1);
        usb.connection.releaseCalls.set(0);
        usb.connection.closeCalls.set(0);
        usb.connection.releaseEntered = entered;
        usb.connection.releaseGate = gate;
        usb.connection.closeDone = done;

        long startMs = System.currentTimeMillis();
        manager.closeDevice(DEVICE);
        long elapsedMs = System.currentTimeMillis() - startMs;
        check(elapsedMs < 500, "closeDevice() returned promptly instead of blocking (" + elapsedMs + "ms)");
        try {
            check(entered.await(2, java.util.concurrent.TimeUnit.SECONDS), "background thread entered releaseInterface()");
            checkEqual(usb.connection.closeCalls.get(), 0, "close() waits for releaseInterface() on background thread");
            gate.countDown();
            check(done.await(2, java.util.concurrent.TimeUnit.SECONDS), "background thread completed close()");
        } catch (InterruptedException e) {
            check(false, "interrupted waiting for USB close");
        }
        checkEqual(usb.connection.releaseCalls.get(), 1, "releaseInterface() called exactly once on close");
        checkEqual(usb.connection.closeCalls.get(), 1, "close() called exactly once on close");
        HIDDeviceManager.release(manager);

        /* Case 2: Missing input endpoint in open() must not block or double-call releaseInterface() */
        manager = startUSB();
        usbDevice.omitInputEndpoint = true;
        entered = new java.util.concurrent.CountDownLatch(1);
        gate = new java.util.concurrent.CountDownLatch(1);
        done = new java.util.concurrent.CountDownLatch(1);
        usb.connection.releaseCalls.set(0);
        usb.connection.closeCalls.set(0);
        usb.connection.releaseEntered = entered;
        usb.connection.releaseGate = gate;
        usb.connection.closeDone = done;

        startMs = System.currentTimeMillis();
        check(!manager.openDevice(DEVICE), "openDevice() fails cleanly without input endpoint");
        elapsedMs = System.currentTimeMillis() - startMs;
        check(elapsedMs < 500, "failed openDevice() returned promptly (" + elapsedMs + "ms)");
        try {
            check(entered.await(2, java.util.concurrent.TimeUnit.SECONDS), "background thread entered releaseInterface() after failed open");
            gate.countDown();
            check(done.await(2, java.util.concurrent.TimeUnit.SECONDS), "background thread completed close() after failed open");
        } catch (InterruptedException e) {
            check(false, "interrupted waiting for failed open cleanup");
        }
        checkEqual(usb.connection.releaseCalls.get(), 1, "releaseInterface() called exactly once on missing input endpoint");
        checkEqual(usb.connection.closeCalls.get(), 1, "close() called exactly once on missing input endpoint");
        HIDDeviceManager.release(manager);

        /* Case 3: Concurrent close() racing with open() mid-claimInterface() must abort open(),
         * release the claimed interface, and not start an orphaned InputThread (#53). */
        manager = startUSB();
        usbDevice.omitInputEndpoint = false;
        java.util.concurrent.CountDownLatch claimEntered = new java.util.concurrent.CountDownLatch(1);
        java.util.concurrent.CountDownLatch claimGate = new java.util.concurrent.CountDownLatch(1);
        done = new java.util.concurrent.CountDownLatch(1);
        usb.connection.releaseCalls.set(0);
        usb.connection.closeCalls.set(0);
        usb.connection.claimEntered = claimEntered;
        usb.connection.claimGate = claimGate;
        usb.connection.releaseEntered = null;
        usb.connection.releaseGate = null;
        usb.connection.closeDone = done;

        final HIDDeviceManager raceManager = manager;
        final boolean[] openResult = new boolean[] { true };
        Thread opener = new Thread(() -> {
            openResult[0] = raceManager.openDevice(DEVICE);
        }, "TestOpenRace");
        opener.start();
        try {
            check(claimEntered.await(2, java.util.concurrent.TimeUnit.SECONDS), "openDevice() entered claimInterface()");
            manager.closeDevice(DEVICE);
            claimGate.countDown();
            opener.join(2000);
            check(done.await(2, java.util.concurrent.TimeUnit.SECONDS), "closeDevice() completed connection close");
        } catch (InterruptedException e) {
            check(false, "interrupted waiting for open/close race");
        }
        check(!opener.isAlive(), "opener thread finished cleanly");
        check(!openResult[0], "openDevice() aborted cleanly after concurrent close()");
        checkEqual(usb.connection.releaseCalls.get(), 1, "claimed interface released exactly once after open/close race");
        checkEqual(usb.connection.closeCalls.get(), 1, "connection closed exactly once after open/close race");
        HIDDeviceManager.release(manager);
    }

    /* Rapid close() -> open() while the old InputThread is still blocked in bulkTransfer() or
     * waitWhileFrozen() must terminate the old InputThread cleanly and release/close only the old
     * connection without disturbing or unclamping the reopened session (#53). */
    private static void usbCloseImmediateReopen() {
        /* Case 1: Old InputThread blocked in bulkTransfer() (ignoring Java interrupt) across close() -> open() */
        HIDDeviceManager manager = startUSB();
        UsbDeviceConnection conn1 = new UsbDeviceConnection();
        UsbDeviceConnection conn2 = new UsbDeviceConnection();
        java.util.concurrent.CountDownLatch bulkEntered1 = new java.util.concurrent.CountDownLatch(1);
        java.util.concurrent.CountDownLatch bulkGate1 = new java.util.concurrent.CountDownLatch(1);
        java.util.concurrent.CountDownLatch closeDone1 = new java.util.concurrent.CountDownLatch(1);
        java.util.concurrent.CountDownLatch bulkEntered2 = new java.util.concurrent.CountDownLatch(1);
        java.util.concurrent.CountDownLatch closeDone2 = new java.util.concurrent.CountDownLatch(1);

        conn1.bulkEntered = bulkEntered1;
        conn1.bulkGate = bulkGate1;
        conn1.closeDone = closeDone1;
        conn2.bulkEntered = bulkEntered2;
        conn2.closeDone = closeDone2;
        usb.nextConnections.addLast(conn1);
        usb.nextConnections.addLast(conn2);

        check(manager.openDevice(DEVICE), "initial openDevice() works");
        try {
            check(bulkEntered1.await(2, java.util.concurrent.TimeUnit.SECONDS), "old InputThread entered bulkTransfer()");
        } catch (InterruptedException e) {
            check(false, "interrupted waiting for old InputThread bulkTransfer()");
        }

        manager.closeDevice(DEVICE);
        checkEqual(conn1.closeCalls.get(), 0, "old connection waits for old InputThread before closing");

        /* Immediately reopen on the same HIDDeviceUSB instance while old InputThread is still blocked */
        check(manager.openDevice(DEVICE), "immediate reopenDevice() works");
        try {
            check(bulkEntered2.await(2, java.util.concurrent.TimeUnit.SECONDS), "new InputThread entered bulkTransfer()");
        } catch (InterruptedException e) {
            check(false, "interrupted waiting for new InputThread bulkTransfer()");
        }
        checkEqual(manager.writeReport(DEVICE, makeReport(1, 16), true), 16, "reopened session accepts feature write");

        /* Unblock old bulkTransfer(): old InputThread must see mThreadRunning==false and exit immediately */
        bulkGate1.countDown();
        try {
            check(closeDone1.await(2, java.util.concurrent.TimeUnit.SECONDS), "old SDLHIDUSBClose finished after old InputThread exited");
        } catch (InterruptedException e) {
            check(false, "interrupted waiting for old connection close");
        }
        checkEqual(conn1.bulkCalls.get(), 1, "old InputThread did not loop back into bulkTransfer() after reopen");
        checkEqual(conn1.releaseCalls.get(), 1, "old connection interface released exactly once");
        checkEqual(conn1.closeCalls.get(), 1, "old connection closed exactly once");
        checkEqual(conn2.releaseCalls.get(), 0, "reopened connection was not released");
        checkEqual(conn2.closeCalls.get(), 0, "reopened connection was not closed");
        checkEqual(manager.writeReport(DEVICE, makeReport(1, 16), true), 16, "reopened session remains claimed and usable");

        manager.closeDevice(DEVICE);
        try {
            check(closeDone2.await(2, java.util.concurrent.TimeUnit.SECONDS), "reopened connection closed cleanly");
        } catch (InterruptedException e) {
            check(false, "interrupted waiting for reopened connection close");
        }
        checkEqual(conn2.releaseCalls.get(), 1, "reopened connection released exactly once on final close");
        checkEqual(conn2.closeCalls.get(), 1, "reopened connection closed exactly once on final close");
        HIDDeviceManager.release(manager);

        /* Case 2: Old InputThread paused inside waitWhileFrozen().releaseInterface() must not clobber
         * mClaimed on a newly reopened connection. */
        manager = startUSB();
        conn1 = new UsbDeviceConnection();
        conn2 = new UsbDeviceConnection();
        java.util.concurrent.CountDownLatch relEntered1 = new java.util.concurrent.CountDownLatch(1);
        java.util.concurrent.CountDownLatch relGate1 = new java.util.concurrent.CountDownLatch(1);
        closeDone1 = new java.util.concurrent.CountDownLatch(1);
        closeDone2 = new java.util.concurrent.CountDownLatch(1);
        conn1.releaseEntered = relEntered1;
        conn1.releaseGate = relGate1;
        conn1.closeDone = closeDone1;
        conn2.closeDone = closeDone2;
        usb.nextConnections.addLast(conn1);
        usb.nextConnections.addLast(conn2);

        check(manager.openDevice(DEVICE), "freeze-race initial openDevice() works");
        manager.setFrozen(true);
        try {
            check(relEntered1.await(2, java.util.concurrent.TimeUnit.SECONDS), "old InputThread entered waitWhileFrozen() releaseInterface()");
        } catch (InterruptedException e) {
            check(false, "interrupted waiting for waitWhileFrozen() releaseInterface()");
        }
        manager.closeDevice(DEVICE);
        manager.setFrozen(false);
        check(manager.openDevice(DEVICE), "reopen during old waitWhileFrozen() works");

        /* Let old InputThread's releaseInterface() return: must NOT clobber conn2's mClaimed */
        relGate1.countDown();
        try {
            check(closeDone1.await(2, java.util.concurrent.TimeUnit.SECONDS), "old frozen connection closed cleanly");
        } catch (InterruptedException e) {
            check(false, "interrupted waiting for old frozen connection close");
        }
        checkEqual(conn1.releaseCalls.get(), 1, "old frozen connection released exactly once (no double release)");
        checkEqual(conn1.closeCalls.get(), 1, "old frozen connection closed exactly once");
        checkEqual(conn2.releaseCalls.get(), 0, "reopened connection undisturbed by old waitWhileFrozen()");
        checkEqual(manager.writeReport(DEVICE, makeReport(1, 16), true), 16, "reopened connection mClaimed not clobbered by old waitWhileFrozen()");

        /* Case 3: Calling open() while already open safely detaches and closes previous connection */
        UsbDeviceConnection conn3 = new UsbDeviceConnection();
        java.util.concurrent.CountDownLatch closeDone3 = new java.util.concurrent.CountDownLatch(1);
        conn3.closeDone = closeDone3;
        usb.nextConnections.addLast(conn3);
        check(manager.openDevice(DEVICE), "re-calling openDevice() while open succeeds");
        try {
            check(closeDone2.await(2, java.util.concurrent.TimeUnit.SECONDS), "previous open connection closed cleanly on re-open");
        } catch (InterruptedException e) {
            check(false, "interrupted waiting for previous connection close on re-open");
        }
        checkEqual(conn2.releaseCalls.get(), 1, "previous open connection released once on re-open");
        checkEqual(conn2.closeCalls.get(), 1, "previous open connection closed once on re-open");
        checkEqual(manager.writeReport(DEVICE, makeReport(1, 16), true), 16, "replacement connection works after re-open");

        manager.closeDevice(DEVICE);
        try {
            check(closeDone3.await(2, java.util.concurrent.TimeUnit.SECONDS), "replacement connection closed cleanly");
        } catch (InterruptedException e) {
            check(false, "interrupted waiting for replacement connection close");
        }
        HIDDeviceManager.release(manager);

        /* Case 4: Two concurrent open() calls racing mid-claimInterface() must not double-close
         * the superseded connection or disturb the winning open(). */
        manager = startUSB();
        conn1 = new UsbDeviceConnection();
        conn2 = new UsbDeviceConnection();
        java.util.concurrent.CountDownLatch claimEntered1 = new java.util.concurrent.CountDownLatch(1);
        java.util.concurrent.CountDownLatch claimGate1 = new java.util.concurrent.CountDownLatch(1);
        closeDone1 = new java.util.concurrent.CountDownLatch(1);
        closeDone2 = new java.util.concurrent.CountDownLatch(1);
        conn1.claimEntered = claimEntered1;
        conn1.claimGate = claimGate1;
        conn1.closeDone = closeDone1;
        conn2.closeDone = closeDone2;
        usb.nextConnections.addLast(conn1);
        usb.nextConnections.addLast(conn2);

        final HIDDeviceManager openRaceMgr = manager;
        final boolean[] firstOpenResult = new boolean[] { true };
        Thread firstOpener = new Thread(() -> {
            firstOpenResult[0] = openRaceMgr.openDevice(DEVICE);
        }, "TestConcurrentOpen");
        firstOpener.start();
        try {
            check(claimEntered1.await(2, java.util.concurrent.TimeUnit.SECONDS), "first open() entered claimInterface()");
            check(manager.openDevice(DEVICE), "second concurrent open() succeeds");
            claimGate1.countDown();
            firstOpener.join(2000);
            check(closeDone1.await(2, java.util.concurrent.TimeUnit.SECONDS), "superseded open() connection closed cleanly");
        } catch (InterruptedException e) {
            check(false, "interrupted waiting for concurrent open() race");
        }
        check(!firstOpener.isAlive(), "first opener thread finished");
        check(!firstOpenResult[0], "superseded first open() returned false");
        checkEqual(conn1.releaseCalls.get(), 1, "superseded open() connection released exactly once");
        checkEqual(conn1.closeCalls.get(), 1, "superseded open() connection closed exactly once");
        checkEqual(conn2.releaseCalls.get(), 0, "winning open() connection not released");
        checkEqual(conn2.closeCalls.get(), 0, "winning open() connection not closed");
        checkEqual(manager.writeReport(DEVICE, makeReport(1, 16), true), 16, "winning open() session remains usable");

        manager.closeDevice(DEVICE);
        try {
            check(closeDone2.await(2, java.util.concurrent.TimeUnit.SECONDS), "winning open() connection closed on teardown");
        } catch (InterruptedException e) {
            check(false, "interrupted waiting for winning open() teardown");
        }
        HIDDeviceManager.release(manager);

        /* Case 5: shutdown() racing with open() mid-claimInterface() must abort open() and release/close
         * the connection exactly once without leaving an orphaned InputThread. */
        manager = startUSB();
        conn1 = new UsbDeviceConnection();
        claimEntered1 = new java.util.concurrent.CountDownLatch(1);
        claimGate1 = new java.util.concurrent.CountDownLatch(1);
        closeDone1 = new java.util.concurrent.CountDownLatch(1);
        conn1.claimEntered = claimEntered1;
        conn1.claimGate = claimGate1;
        conn1.closeDone = closeDone1;
        usb.nextConnections.addLast(conn1);

        final HIDDeviceManager shutdownRaceMgr = manager;
        final boolean[] openDuringShutdown = new boolean[] { true };
        Thread shutdownOpener = new Thread(() -> {
            openDuringShutdown[0] = shutdownRaceMgr.openDevice(DEVICE);
        }, "TestOpenShutdownRace");
        shutdownOpener.start();
        try {
            check(claimEntered1.await(2, java.util.concurrent.TimeUnit.SECONDS), "open() entered claimInterface() before shutdown()");
            HIDDeviceManager.release(manager);
            claimGate1.countDown();
            shutdownOpener.join(2000);
            check(closeDone1.await(2, java.util.concurrent.TimeUnit.SECONDS), "open() aborted by shutdown() closed cleanly");
        } catch (InterruptedException e) {
            check(false, "interrupted waiting for open/shutdown race");
        }
        check(!shutdownOpener.isAlive(), "shutdown opener thread finished");
        check(!openDuringShutdown[0], "open() aborted cleanly when shutdown() raced with claimInterface()");
        checkEqual(conn1.releaseCalls.get(), 1, "shutdown-raced connection released exactly once");
        checkEqual(conn1.closeCalls.get(), 1, "shutdown-raced connection closed exactly once");
    }

    public static void main(String[] args) {
        switch (args[0]) {
            case "ble_early_disconnect":
                bleEarlyDisconnect();
                break;
            case "ble_lost_answer":
                bleLostAnswer();
                break;
            case "ble_refused_request":
                bleRefusedRequest();
                break;
            case "ble_report_length":
                bleReportLength();
                break;
            case "ble_slow_answer":
                bleSlowAnswer();
                break;
            case "broadcast_without_device":
                broadcastWithoutDevice();
                break;
            case "usb_report_id":
                usbReportID();
                break;
            case "usb_close_nonblocking_and_single_release":
                usbCloseNonblockingAndSingleRelease();
                break;
            case "usb_close_immediate_reopen":
                usbCloseImmediateReopen();
                break;
            default:
                throw new IllegalArgumentException(args[0]);
        }
        System.exit(failed ? 1 : 0);
    }
}
