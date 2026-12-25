package com.flynncomm.fcmcpux.display;

import java.io.DataInputStream;
import java.io.IOException;
import java.io.OutputStream;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.net.SocketTimeoutException;
import java.net.UnknownHostException;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.FutureTask;

/** A single outbound connection. Never queue more than one frame for the UI. */
final class DisplayLink extends Thread {
    private static final int PORT = 47680;
    static final int DISPLAY = 0, BTOP = 1, FREEDOOM = 2;
    final int kind;
    private final DisplayActivity activity;
    private final InetAddress host;
    private final Socket socket = new Socket();

    DisplayLink(DisplayActivity activity, InetAddress host, int kind) {
        super("FCMCPUx link");
        this.activity = activity;
        this.host = host;
        this.kind = kind;
    }

    // Numeric private LAN addresses only. Do not send the address to a DNS resolver.
    static InetAddress lanAddress(String text) {
        String[] fields = text.trim().split("\\.", -1);
        if (fields.length != 4) return null;
        byte[] address = new byte[4];
        for (int i = 0; i < fields.length; ++i) {
            if (!fields[i].matches("0|[1-9][0-9]{0,2}")) return null;
            int octet = Integer.parseInt(fields[i]);
            if (octet > 255) return null;
            address[i] = (byte)octet;
        }
        try {
            InetAddress ip = InetAddress.getByAddress(address);
            return ip.isSiteLocalAddress() ? ip : null;
        } catch (UnknownHostException invalid) {
            return null;
        }
    }

    void cancel() {
        interrupt();
        try {
            socket.close();
        } catch (IOException ignored) {}
    }

    @Override public void run() {
        String reason = "Host disconnected";
        try (Socket connection = socket) {
            InetSocketAddress endpoint = host == null ? new InetSocketAddress("127.0.0.1", PORT + kind)
                                                      : new InetSocketAddress(host, PORT);
            connection.connect(endpoint, 4000);
            connection.setSoTimeout(5000);
            connection.setTcpNoDelay(true);
            DataInputStream in = new DataInputStream(connection.getInputStream());
            OutputStream out = connection.getOutputStream();
            byte[] data = new byte[8 + 400 * 240 + 256 * 64];
            while (!isInterrupted()) {
                in.readFully(data, 0, 8);
                int size = DisplayActivity.recordLength(data, kind == BTOP);
                if (size < 8 || size > data.length) {
                    reason = "Invalid frame header";
                    break;
                }
                in.readFully(data, 8, size - 8);
                FutureTask<Boolean> frame = new FutureTask<>(() -> activity.showFrame(this, data, size));
                activity.runOnUiThread(frame);
                if (!frame.get()) {
                    reason = "Frame rejected";
                    break;
                }
                out.write(data, 0, 64);
            }
        } catch (InterruptedException cancelled) {
            return;
        } catch (SocketTimeoutException timeout) {
            reason = "Host timed out";
        } catch (IOException | ExecutionException failure) {
            if (!socket.isConnected()) reason = "Host unavailable";
        }
        String message = reason;
        activity.runOnUiThread(() -> activity.ended(this, message));
    }
}
