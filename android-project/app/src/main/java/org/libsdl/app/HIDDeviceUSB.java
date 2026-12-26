package org.libsdl.app;

import android.hardware.usb.*;
import android.os.Build;
import android.util.Log;
import java.util.Arrays;
import java.util.Locale;

class HIDDeviceUSB implements HIDDevice {

    private static final String TAG = "hidapi";

    protected HIDDeviceManager mManager;
    protected UsbDevice mDevice;
    protected int mInterfaceIndex;
    protected int mInterface;
    protected int mDeviceId;
    protected volatile UsbDeviceConnection mConnection;
    protected volatile UsbEndpoint mInputEndpoint;
    protected volatile UsbEndpoint mOutputEndpoint;
    protected InputThread mInputThread;
    protected volatile boolean mRunning;
    protected volatile boolean mFrozen;
    protected final Object mFrozenLock = new Object();
    protected volatile boolean mClaimed;

    public HIDDeviceUSB(HIDDeviceManager manager, UsbDevice usbDevice, int interface_index) {
        mManager = manager;
        mDevice = usbDevice;
        mInterfaceIndex = interface_index;
        mInterface = mDevice.getInterface(mInterfaceIndex).getId();
        mDeviceId = manager.getDeviceIDForIdentifier(getIdentifier());
        mRunning = false;
        mClaimed = false;
    }

    String getIdentifier() {
        return String.format(Locale.ENGLISH, "%s/%x/%x/%d", mDevice.getDeviceName(), mDevice.getVendorId(), mDevice.getProductId(), mInterfaceIndex);
    }

    @Override
    public int getId() {
        return mDeviceId;
    }

    @Override
    public int getVendorId() {
        return mDevice.getVendorId();
    }

    @Override
    public int getProductId() {
        return mDevice.getProductId();
    }

    @Override
    public String getSerialNumber() {
        String result = null;
        try {
            result = mDevice.getSerialNumber();
        }
        catch (Exception exception) {
            //Log.w(TAG, "App permissions mean we cannot get serial number for device " + getDeviceName() + " message: " + exception.getMessage());
        }
        if (result == null) {
            result = "";
        }
        return result;
    }

    @Override
    public int getVersion() {
        return 0;
    }

    @Override
    public String getManufacturerName() {
        String result;
        result = mDevice.getManufacturerName();
        if (result == null) {
            result = String.format("%x", getVendorId());
        }
        return result;
    }

    @Override
    public String getProductName() {
        String result;
        result = mDevice.getProductName();
        if (result == null) {
            result = String.format("%x", getProductId());
        }
        return result;
    }

    @Override
    public UsbDevice getDevice() {
        return mDevice;
    }

    String getDeviceName() {
        return getManufacturerName() + " " + getProductName() + "(0x" + String.format("%x", getVendorId()) + "/0x" + String.format("%x", getProductId()) + ")";
    }

    @Override
    public boolean open() {
        HIDDeviceManager manager = mManager;
        if (manager == null) {
            return false;
        }

        // Safely detach/close any existing connection before opening a new one.
        boolean hadActive;
        synchronized (this) {
            hadActive = (mConnection != null || mInputThread != null);
        }
        if (hadActive) {
            close();
        }

        UsbDeviceConnection connection = manager.getUSBManager().openDevice(mDevice);
        if (connection == null) {
            Log.w(TAG, "Unable to open USB device " + getDeviceName());
            return false;
        }

        InputThread prevThread = null;
        UsbDeviceConnection prevConnection = null;
        UsbInterface prevIface = null;
        boolean prevClaimed = false;
        synchronized (this) {
            if (mConnection != null || mInputThread != null) {
                mRunning = false;
                prevThread = mInputThread;
                mInputThread = null;
                prevConnection = mConnection;
                prevClaimed = mClaimed;
                prevIface = (mDevice != null) ? mDevice.getInterface(mInterfaceIndex) : null;
            }
            mConnection = connection;
            mClaimed = false;
            mInputEndpoint = null;
            mOutputEndpoint = null;
        }
        if (prevThread != null || prevConnection != null) {
            closeDetached(prevThread, prevConnection, prevIface, prevClaimed);
        }

        // Force claim our interface
        UsbInterface iface = mDevice.getInterface(mInterfaceIndex);
        if (!connection.claimInterface(iface, true)) {
            Log.w(TAG, "Failed to claim interfaces on USB device " + getDeviceName());
            closeIfCurrent(connection);
            return false;
        }
        synchronized (this) {
            if (mConnection != connection) {
                // close() or another open() raced with claimInterface() and detached this connection.
                try {
                    connection.releaseInterface(iface);
                } catch (Exception e) {
                    Log.w(TAG, "Exception releasing USB interface after close race: " + e);
                }
                try {
                    connection.close();
                } catch (Exception e) {
                    Log.w(TAG, "Exception closing USB connection after close race: " + e);
                }
                return false;
            }
            mClaimed = true;
        }

        // Find the endpoints
        UsbEndpoint inputEndpoint = null;
        UsbEndpoint outputEndpoint = null;
        for (int j = 0; j < iface.getEndpointCount(); j++) {
            UsbEndpoint endpt = iface.getEndpoint(j);
            switch (endpt.getDirection()) {
            case UsbConstants.USB_DIR_IN:
                if (inputEndpoint == null) {
                    inputEndpoint = endpt;
                }
                break;
            case UsbConstants.USB_DIR_OUT:
                if (outputEndpoint == null) {
                    outputEndpoint = endpt;
                }
                break;
            }
        }

        // Make sure the required endpoints were present. The original Steam Controller and the wireless dongle for it do NOT
        // actually have -- or require -- output endpoints, so we need to accept only an input one for them or else we'll fall
        // back to the Android system gamepad functionality (and lose our paddles et al).
        if (inputEndpoint == null) {
            Log.w(TAG, "Missing required endpoint on USB device " + getDeviceName());
            closeIfCurrent(connection);
            return false;
        }

        // Start listening for input
        synchronized (this) {
            if (mConnection != connection) {
                return false;
            }
            mInputEndpoint = inputEndpoint;
            mOutputEndpoint = outputEndpoint;
            mRunning = true;
            mInputThread = new InputThread(connection, inputEndpoint);
            mInputThread.start();
        }

        return true;
    }

    @Override
    public int writeReport(byte[] report, boolean feature) {
        UsbDeviceConnection connection = mConnection;
        if (connection == null) {
            Log.w(TAG, "writeReport() called with no device connection");
            return -1;
        }

        if (!mClaimed) {
            Log.w(TAG, "writeReport() called but some other process currently owns the USB device");
            return -1;
        }

        if (feature) {
            int res = -1;
            int offset = 0;
            int length = report.length;
            boolean skipped_report_id = false;
            int report_number = report[0] & 0xFF;

            if (report_number == 0x0) {
                ++offset;
                --length;
                skipped_report_id = true;
            }

            res = connection.controlTransfer(
                UsbConstants.USB_TYPE_CLASS | 0x01 /*RECIPIENT_INTERFACE*/ | UsbConstants.USB_DIR_OUT,
                0x09/*HID set_report*/,
                (3/*HID feature*/ << 8) | report_number,
                mInterface,
                report, offset, length,
                1000/*timeout millis*/);

            if (res < 0) {
                Log.w(TAG, "writeFeatureReport() returned " + res + " on device " + getDeviceName());
                return -1;
            }

            if (skipped_report_id) {
                ++length;
            }
            return length;
        } else {
            UsbEndpoint outputEndpoint = mOutputEndpoint;
            if (outputEndpoint == null)
            {
                Log.e(TAG, "Tried to write an output report to an interface with no output endpoint!");
                return -1;
            }
            int res = connection.bulkTransfer(outputEndpoint, report, report.length, 1000);
            if (res != report.length) {
                Log.w(TAG, "writeOutputReport() returned " + res + " on device " + getDeviceName());
            }
            return res;
        }
    }

    @Override
    public boolean readReport(byte[] report, boolean feature) {
        int res = -1;
        int offset = 0;
        int length = report.length;
        boolean skipped_report_id = false;
        int report_number = report[0] & 0xFF;

        UsbDeviceConnection connection = mConnection;
        if (connection == null) {
            Log.w(TAG, "readReport() called with no device connection");
            return false;
        }
        if (!mClaimed) {
            if (feature) {
                return false;
            }
            return true;            
        }

        if (report_number == 0x0) {
            /* Offset the return buffer by 1, so that the report ID
               will remain in byte 0. */
            ++offset;
            --length;
            skipped_report_id = true;
        }

        res = connection.controlTransfer(
            UsbConstants.USB_TYPE_CLASS | 0x01 /*RECIPIENT_INTERFACE*/ | UsbConstants.USB_DIR_IN,
            0x01/*HID get_report*/,
            ((feature ? 3/*HID feature*/ : 1/*HID Input*/) << 8) | report_number,
            mInterface,
            report, offset, length,
            1000/*timeout millis*/);

        if (res < 0) {
            Log.w(TAG, "getFeatureReport() returned " + res + " on device " + getDeviceName());
            return false;
        }

        if (skipped_report_id) {
            ++res;
            ++length;
        }

        byte[] data;
        if (res == length) {
            data = report;
        } else {
            data = Arrays.copyOfRange(report, 0, res);
        }
        mManager.HIDDeviceReportResponse(mDeviceId, data);

        return true;
    }

    private void closeIfCurrent(UsbDeviceConnection expectedConnection) {
        final InputThread inputThread;
        final UsbDeviceConnection connection;
        final UsbInterface iface;
        final boolean claimed;

        synchronized (this) {
            if (mConnection != expectedConnection) {
                return;
            }
            mRunning = false;
            inputThread = mInputThread;
            mInputThread = null;
            connection = mConnection;
            mConnection = null;
            mInputEndpoint = null;
            mOutputEndpoint = null;
            claimed = mClaimed;
            mClaimed = false;
            iface = (mDevice != null) ? mDevice.getInterface(mInterfaceIndex) : null;
        }

        closeDetached(inputThread, connection, iface, claimed);
    }

    private void closeDetached(
        final InputThread inputThread,
        final UsbDeviceConnection connection,
        final UsbInterface iface,
        final boolean claimed) {
        if (inputThread != null) {
            inputThread.stopRunning();
        }

        synchronized (mFrozenLock) {
            mFrozenLock.notifyAll();
        }

        if (inputThread != null || connection != null) {
            // Offload input-thread join and blocking USB kernel ioctls (releaseInterface/close)
            // so callers holding SDL_joystick_lock cannot stall the Android UI thread into an ANR.
            Thread closeThread = new Thread(new Runnable() {
                @Override
                public void run() {
                    if (inputThread != null) {
                        while (inputThread.isAlive()) {
                            inputThread.interrupt();
                            try {
                                inputThread.join(100);
                            } catch (InterruptedException e) {
                                // Keep trying until we're done
                            }
                        }
                    }
                    if (connection != null) {
                        boolean shouldRelease = (inputThread != null) ? inputThread.isInterfaceClaimed() : claimed;
                        if (shouldRelease && iface != null) {
                            try {
                                connection.releaseInterface(iface);
                            } catch (Exception e) {
                                Log.w(TAG, "Exception releasing USB interface: " + e);
                            }
                        }
                        try {
                            connection.close();
                        } catch (Exception e) {
                            Log.w(TAG, "Exception closing USB connection: " + e);
                        }
                    }
                }
            }, "SDLHIDUSBClose");
            closeThread.setDaemon(true);
            closeThread.start();
        }
    }

    @Override
    public void close() {
        final InputThread inputThread;
        final UsbDeviceConnection connection;
        final UsbInterface iface;
        final boolean claimed;

        synchronized (this) {
            mRunning = false;
            inputThread = mInputThread;
            mInputThread = null;
            connection = mConnection;
            mConnection = null;
            mInputEndpoint = null;
            mOutputEndpoint = null;
            claimed = mClaimed;
            mClaimed = false;
            iface = (mDevice != null) ? mDevice.getInterface(mInterfaceIndex) : null;
        }

        closeDetached(inputThread, connection, iface, claimed);
    }

    @Override
    public void shutdown() {
        close();
        mManager = null;
    }

    @Override
    public void setFrozen(boolean frozen) {
        synchronized (mFrozenLock) {
            mFrozen = frozen;
            mFrozenLock.notifyAll();
        }
    }

    protected class InputThread extends Thread {
        private final UsbDeviceConnection mThreadConnection;
        private final UsbEndpoint mThreadInputEndpoint;
        private volatile boolean mThreadRunning = true;
        private volatile boolean mThreadClaimed = true;

        InputThread(UsbDeviceConnection connection, UsbEndpoint inputEndpoint) {
            mThreadConnection = connection;
            mThreadInputEndpoint = inputEndpoint;
        }

        void stopRunning() {
            mThreadRunning = false;
            interrupt();
        }

        boolean isInterfaceClaimed() {
            return mThreadClaimed;
        }

        // Release our claim on the interface while we're frozen so the system can use the device, and
        // reclaim it when we're unfrozen. This is called on the input thread so the UI thread never blocks
        // on USB calls.
        private void waitWhileFrozen() {
            UsbInterface iface = mDevice.getInterface(mInterfaceIndex);
            if (mThreadClaimed) {
                if (mThreadConnection.releaseInterface(iface)) {
                    mThreadClaimed = false;
                    synchronized (HIDDeviceUSB.this) {
                        if (mConnection == mThreadConnection) {
                            mClaimed = false;
                        }
                    }
                } else {
                    Log.e(TAG, "Tried to release claim on USB device, but failed!");
                }
            }

            synchronized (mFrozenLock) {
                while (mThreadRunning && mFrozen) {
                    try {
                        mFrozenLock.wait();
                    } catch (InterruptedException e) {
                        // close() interrupts us when it's time to stop
                    }
                }
            }

            if (mThreadRunning && !mThreadClaimed) {
                if (mThreadConnection.claimInterface(iface, true)) {
                    mThreadClaimed = true;
                    synchronized (HIDDeviceUSB.this) {
                        if (mConnection == mThreadConnection) {
                            mClaimed = true;
                        }
                    }
                } else {
                    Log.e(TAG, "Tried to regain claim on USB device, but failed!");
                }
            }
        }

        @Override
        public void run() {
            int packetSize = mThreadInputEndpoint.getMaxPacketSize();
            byte[] packet = new byte[packetSize];
            while (mThreadRunning) {
                if (mFrozen) {
                    waitWhileFrozen();
                    continue;
                }

                int r;
                try
                {
                    r = mThreadConnection.bulkTransfer(mThreadInputEndpoint, packet, packetSize, 1000);
                }
                catch (Exception e)
                {
                    Log.v(TAG, "Exception in UsbDeviceConnection bulktransfer: " + e);
                    break;
                }
                if (r < 0) {
                    // Could be a timeout or an I/O error
                }
                if (r > 0) {
                    byte[] data;
                    if (r == packetSize) {
                        data = packet;
                    } else {
                        data = Arrays.copyOfRange(packet, 0, r);
                    }

                    if (mThreadRunning && !mFrozen) {
                        HIDDeviceManager manager = mManager;
                        if (manager != null) {
                            manager.HIDDeviceInputReport(mDeviceId, data);
                        }
                    }
                }
            }
        }
    }
}
