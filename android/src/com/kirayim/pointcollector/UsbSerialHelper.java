package com.kirayim.pointcollector;

import android.app.Activity;
import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.hardware.usb.UsbConstants;
import android.hardware.usb.UsbDevice;
import android.hardware.usb.UsbDeviceConnection;
import android.hardware.usb.UsbEndpoint;
import android.hardware.usb.UsbInterface;
import android.hardware.usb.UsbManager;
import android.os.Build;
import android.view.WindowManager;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Map;

/**
 * Minimal USB-serial helper for Android's UsbManager, called from C++ via QJniObject.
 * Supports CDC-ACM (u-blox, Septentrio, NovAtel native USB), Prolific PL2303, FTDI,
 * Silicon Labs CP210x, and WCH CH340/CH341.
 */
public final class UsbSerialHelper {
    private static final String ACTION_USB_PERMISSION = "com.kirayim.pointcollector.USB_PERMISSION";

    private static final int VID_FTDI = 0x0403;
    private static final int VID_PROLIFIC = 0x067B;
    private static final int VID_CP210X = 0x10C4;
    private static final int VID_CH340 = 0x1A86;

    private static final int STATUS_OK = 0;
    private static final int STATUS_PERMISSION_PENDING = 1;
    private static final int STATUS_ERROR = -1;

    private static final Object LOCK = new Object();
    private static UsbDevice sDevice;
    private static UsbDeviceConnection sConnection;
    private static UsbInterface sDataInterface;
    private static UsbInterface sControlInterface;
    private static UsbEndpoint sInEndpoint;
    private static UsbEndpoint sOutEndpoint;
    private static boolean sIsFtdi;
    private static boolean sPl2303Initialized;
    private static String sLastError = "";

    private UsbSerialHelper() {}

    public static String getLastError() {
        synchronized (LOCK) {
            return sLastError;
        }
    }

    public static String[] listDevices(Context context) {
        if (context == null) return new String[0];
        try {
            UsbManager manager = (UsbManager) context.getSystemService(Context.USB_SERVICE);
            if (manager == null) return new String[0];

            List<String> result = new ArrayList<>();
            for (Map.Entry<String, UsbDevice> entry : manager.getDeviceList().entrySet()) {
                UsbDevice dev = entry.getValue();
                if (findBulkInEndpoint(dev) == null) continue;
                String product = null;
                try {
                    product = dev.getProductName();
                } catch (SecurityException ignored) {
                    // Android 10+ may restrict product/serial queries before USB permission is granted.
                }
                String vidPid = String.format("%04X:%04X", dev.getVendorId(), dev.getProductId());
                String label = (product != null && !product.isEmpty())
                        ? String.format("%s — %s (%s)", dev.getDeviceName(), product, vidPid)
                        : String.format("%s — %s", dev.getDeviceName(), vidPid);
                result.add(label);
            }
            return result.toArray(new String[0]);
        } catch (Throwable t) {
            synchronized (LOCK) {
                sLastError = "listDevices error: " + t.getMessage();
            }
            return new String[0];
        }
    }

    public static boolean hasPermission(Context context, String deviceSpec) {
        if (context == null) return false;
        try {
            UsbManager manager = (UsbManager) context.getSystemService(Context.USB_SERVICE);
            if (manager == null) return false;
            UsbDevice dev = findDevice(manager, deviceSpec);
            return dev != null && manager.hasPermission(dev);
        } catch (Throwable t) {
            return false;
        }
    }

    public static int open(Context context, String deviceSpec, int baudRate) {
        synchronized (LOCK) {
            closeLocked();
            sLastError = "";
            try {
                if (context == null) {
                    sLastError = "Android context unavailable";
                    return STATUS_ERROR;
                }
                UsbManager manager = (UsbManager) context.getSystemService(Context.USB_SERVICE);
                if (manager == null) {
                    sLastError = "USB host service unavailable";
                    return STATUS_ERROR;
                }
                UsbDevice dev = findDevice(manager, deviceSpec);
                if (dev == null) {
                    sLastError = "USB device not found: " + extractDeviceName(deviceSpec);
                    return STATUS_ERROR;
                }
                if (!manager.hasPermission(dev)) {
                    Intent intent = new Intent(ACTION_USB_PERMISSION);
                    intent.setPackage(context.getPackageName());
                    int flags = PendingIntent.FLAG_UPDATE_CURRENT;
                    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                        flags |= PendingIntent.FLAG_MUTABLE;
                    }
                    PendingIntent pi = PendingIntent.getBroadcast(context, 0, intent, flags);
                    manager.requestPermission(dev, pi);
                    sLastError = "Waiting for USB permission";
                    return STATUS_PERMISSION_PENDING;
                }

                UsbInterface dataIface = null;
                UsbInterface ctrlIface = null;
                UsbEndpoint inEp = null;
                UsbEndpoint outEp = null;
                for (int i = 0; i < dev.getInterfaceCount(); ++i) {
                    UsbInterface iface = dev.getInterface(i);
                    if (iface.getInterfaceClass() == UsbConstants.USB_CLASS_COMM && ctrlIface == null) {
                        ctrlIface = iface;
                    }
                    UsbEndpoint ifaceIn = null;
                    UsbEndpoint ifaceOut = null;
                    for (int e = 0; e < iface.getEndpointCount(); ++e) {
                        UsbEndpoint ep = iface.getEndpoint(e);
                        if (ep.getType() != UsbConstants.USB_ENDPOINT_XFER_BULK) continue;
                        if (ep.getDirection() == UsbConstants.USB_DIR_IN && ifaceIn == null) {
                            ifaceIn = ep;
                        } else if (ep.getDirection() == UsbConstants.USB_DIR_OUT && ifaceOut == null) {
                            ifaceOut = ep;
                        }
                    }
                    if (ifaceIn != null) {
                        dataIface = iface;
                        inEp = ifaceIn;
                        outEp = ifaceOut;
                        break;
                    }
                }
                if (dataIface == null || inEp == null) {
                    sLastError = "No bulk-IN endpoint on USB device";
                    return STATUS_ERROR;
                }

                UsbDeviceConnection conn = manager.openDevice(dev);
                if (conn == null) {
                    sLastError = "Failed to open USB device";
                    return STATUS_ERROR;
                }
                if (ctrlIface != null && ctrlIface != dataIface) {
                    conn.claimInterface(ctrlIface, true);
                }
                if (!conn.claimInterface(dataIface, true)) {
                    conn.close();
                    sLastError = "Failed to claim USB interface";
                    return STATUS_ERROR;
                }

                sDevice = dev;
                sConnection = conn;
                sDataInterface = dataIface;
                sControlInterface = ctrlIface;
                sInEndpoint = inEp;
                sOutEndpoint = outEp;
                sIsFtdi = (dev.getVendorId() == VID_FTDI);
                sPl2303Initialized = false;

                if (!setBaudRateLocked(baudRate)) {
                    closeLocked();
                    return STATUS_ERROR;
                }
                return STATUS_OK;
            } catch (Throwable t) {
                closeLocked();
                sLastError = "USB open error: " + t.getMessage();
                return STATUS_ERROR;
            }
        }
    }

    public static boolean setBaudRate(int baudRate) {
        synchronized (LOCK) {
            return setBaudRateLocked(baudRate);
        }
    }

    public static byte[] read(int timeoutMs) {
        UsbDeviceConnection conn;
        UsbEndpoint inEp;
        boolean isFtdi;
        synchronized (LOCK) {
            conn = sConnection;
            inEp = sInEndpoint;
            isFtdi = sIsFtdi;
        }
        if (conn == null || inEp == null) return null;

        byte[] buf = new byte[4096];
        int n = conn.bulkTransfer(inEp, buf, buf.length, timeoutMs);
        if (n <= 0) return new byte[0];

        if (!isFtdi) {
            return Arrays.copyOf(buf, n);
        }
        // FTDI prefixes every maxPacketSize (usually 64) USB packet with 2 modem status bytes.
        int pktSize = Math.max(inEp.getMaxPacketSize(), 64);
        byte[] out = new byte[n];
        int outPos = 0;
        for (int off = 0; off < n; off += pktSize) {
            int chunk = Math.min(pktSize, n - off);
            if (chunk > 2) {
                System.arraycopy(buf, off + 2, out, outPos, chunk - 2);
                outPos += chunk - 2;
            }
        }
        return Arrays.copyOf(out, outPos);
    }

    public static int write(byte[] data, int timeoutMs) {
        UsbDeviceConnection conn;
        UsbEndpoint outEp;
        synchronized (LOCK) {
            conn = sConnection;
            outEp = sOutEndpoint;
        }
        if (conn == null || outEp == null || data == null) return -1;
        return conn.bulkTransfer(outEp, data, data.length, timeoutMs);
    }

    public static void setKeepScreenOn(final Activity activity, final boolean keepOn) {
        if (activity == null) return;
        activity.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                if (keepOn) {
                    activity.getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                } else {
                    activity.getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                }
            }
        });
    }

    public static void close() {
        synchronized (LOCK) {
            closeLocked();
        }
    }

    private static void closeLocked() {
        if (sConnection != null) {
            if (sDataInterface != null) sConnection.releaseInterface(sDataInterface);
            if (sControlInterface != null && sControlInterface != sDataInterface) {
                sConnection.releaseInterface(sControlInterface);
            }
            sConnection.close();
        }
        sConnection = null;
        sDevice = null;
        sDataInterface = null;
        sControlInterface = null;
        sInEndpoint = null;
        sOutEndpoint = null;
        sIsFtdi = false;
        sPl2303Initialized = false;
    }

    private static String extractDeviceName(String deviceSpec) {
        if (deviceSpec == null) return "";
        int sep = deviceSpec.indexOf(" — ");
        return sep >= 0 ? deviceSpec.substring(0, sep).trim() : deviceSpec.trim();
    }

    private static UsbDevice findDevice(UsbManager manager, String deviceSpec) {
        String name = extractDeviceName(deviceSpec);
        return manager.getDeviceList().get(name);
    }

    private static UsbEndpoint findBulkInEndpoint(UsbDevice dev) {
        for (int i = 0; i < dev.getInterfaceCount(); ++i) {
            UsbInterface iface = dev.getInterface(i);
            for (int e = 0; e < iface.getEndpointCount(); ++e) {
                UsbEndpoint ep = iface.getEndpoint(e);
                if (ep.getType() == UsbConstants.USB_ENDPOINT_XFER_BULK
                        && ep.getDirection() == UsbConstants.USB_DIR_IN) {
                    return ep;
                }
            }
        }
        return null;
    }

    private static boolean setBaudRateLocked(int baudRate) {
        if (sConnection == null || sDevice == null) {
            sLastError = "USB device not open";
            return false;
        }
        int vid = sDevice.getVendorId();
        int ifaceIdx = sControlInterface != null ? sControlInterface.getId() : sDataInterface.getId();

        if (vid == VID_FTDI) {
            return configureFtdi(sConnection, baudRate);
        } else if (vid == VID_CP210X) {
            return configureCp210x(sConnection, ifaceIdx, baudRate);
        } else if (vid == VID_CH340) {
            return configureCh340(sConnection, baudRate);
        } else if (vid == VID_PROLIFIC) {
            return configurePl2303(sConnection, ifaceIdx, baudRate);
        } else {
            return configureCdcAcm(sConnection, ifaceIdx, baudRate);
        }
    }

    private static boolean configurePl2303(UsbDeviceConnection conn, int ifaceIdx, int baudRate) {
        if (!sPl2303Initialized) {
            byte[] buf = new byte[1];
            conn.controlTransfer(0xC0, 0x01, 0x8484, 0, buf, 1, 500);
            conn.controlTransfer(0x40, 0x01, 0x0404, 0, null, 0, 500);
            conn.controlTransfer(0xC0, 0x01, 0x8484, 0, buf, 1, 500);
            conn.controlTransfer(0xC0, 0x01, 0x8383, 0, buf, 1, 500);
            conn.controlTransfer(0xC0, 0x01, 0x8484, 0, buf, 1, 500);
            conn.controlTransfer(0x40, 0x01, 0x0404, 1, null, 0, 500);
            conn.controlTransfer(0xC0, 0x01, 0x8484, 0, buf, 1, 500);
            conn.controlTransfer(0xC0, 0x01, 0x8383, 0, buf, 1, 500);
            conn.controlTransfer(0x40, 0x01, 0x0000, 1, null, 0, 500);
            conn.controlTransfer(0x40, 0x01, 0x0001, 0, null, 0, 500);
            conn.controlTransfer(0x40, 0x01, 0x0002, 0x0044, null, 0, 500);
            sPl2303Initialized = true;
        }
        // Reset upstream/downstream pipes before changing baud rate.
        conn.controlTransfer(0x40, 0x01, 0x0008, 0, null, 0, 500);
        conn.controlTransfer(0x40, 0x01, 0x0009, 0, null, 0, 500);
        return configureCdcAcm(conn, ifaceIdx, baudRate);
    }

    private static boolean configureCdcAcm(UsbDeviceConnection conn, int ifaceIdx, int baudRate) {
        byte[] lineCoding = new byte[] {
            (byte) (baudRate & 0xFF),
            (byte) ((baudRate >> 8) & 0xFF),
            (byte) ((baudRate >> 16) & 0xFF),
            (byte) ((baudRate >> 24) & 0xFF),
            0x00, // 1 stop bit
            0x00, // no parity
            0x08  // 8 data bits
        };
        // Some native-USB CDC receivers (e.g. u-blox/Septentrio) ignore SET_LINE_CODING;
        // send it best-effort and still assert DTR+RTS so they start streaming.
        conn.controlTransfer(0x21, 0x20, 0, ifaceIdx, lineCoding, lineCoding.length, 500);
        conn.controlTransfer(0x21, 0x22, 0x03, ifaceIdx, null, 0, 500);
        return true;
    }

    private static boolean configureFtdi(UsbDeviceConnection conn, int baudRate) {
        conn.controlTransfer(0x40, 0x00, 0x0000, 0, null, 0, 500); // reset
        conn.controlTransfer(0x40, 0x01, 0x0303, 0, null, 0, 500); // DTR + RTS
        conn.controlTransfer(0x40, 0x04, 0x0008, 0, null, 0, 500); // 8N1
        int divisor = Math.max(1, (3000000 + baudRate / 2) / baudRate);
        int r = conn.controlTransfer(0x40, 0x03, divisor & 0xFFFF, (divisor >> 16) & 0xFFFF, null, 0, 500);
        if (r < 0) {
            sLastError = "FTDI setBaudRate failed (" + r + ")";
            return false;
        }
        return true;
    }

    private static boolean configureCp210x(UsbDeviceConnection conn, int ifaceIdx, int baudRate) {
        conn.controlTransfer(0x41, 0x00, 0x0001, ifaceIdx, null, 0, 500); // IFC_ENABLE
        conn.controlTransfer(0x41, 0x03, 0x0800, ifaceIdx, null, 0, 500); // 8N1
        conn.controlTransfer(0x41, 0x07, 0x0303, ifaceIdx, null, 0, 500); // DTR + RTS
        byte[] baud = new byte[] {
            (byte) (baudRate & 0xFF),
            (byte) ((baudRate >> 8) & 0xFF),
            (byte) ((baudRate >> 16) & 0xFF),
            (byte) ((baudRate >> 24) & 0xFF)
        };
        int r = conn.controlTransfer(0x41, 0x1E, 0, ifaceIdx, baud, baud.length, 500);
        if (r < 0) {
            sLastError = "CP210x SET_BAUDRATE failed (" + r + ")";
            return false;
        }
        return true;
    }

    private static boolean configureCh340(UsbDeviceConnection conn, int baudRate) {
        conn.controlTransfer(0x40, 0xA1, 0, 0, null, 0, 500);
        long factor = 1532620800L / baudRate;
        int divisor = 3;
        while (factor > 0xFFF0 && divisor > 0) {
            factor >>= 3;
            divisor--;
        }
        factor = 0x10000 - factor;
        int a = (int) ((factor & 0xFF00) | divisor);
        int b = (int) (factor & 0xFF);
        int r = conn.controlTransfer(0x40, 0x9A, 0x1312, a, null, 0, 500);
        conn.controlTransfer(0x40, 0x9A, 0x0F2C, b, null, 0, 500);
        conn.controlTransfer(0x40, 0x9A, 0x2518, 0x00C3, null, 0, 500); // 8N1
        conn.controlTransfer(0x40, 0xA4, ~0x60 & 0xFF, 0, null, 0, 500); // DTR + RTS
        if (r < 0) {
            sLastError = "CH340 setBaudRate failed (" + r + ")";
            return false;
        }
        return true;
    }
}
