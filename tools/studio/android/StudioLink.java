package com.flynncomm.fcmcpux.studio;

import android.app.Activity;
import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.io.IOException;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.FutureTask;

/** One FCS1 frame in flight. Surface and input callbacks run on the UI thread. */
public abstract class StudioLink extends Thread {
    private final Activity activity;
    private final Socket socket = new Socket();
    private final byte[] data = new byte[1200*540*2 + 203];
    private boolean first = true;

    protected StudioLink(Activity activity) { this.activity = activity; }
    protected abstract Integer show(byte[] data, int size, boolean first);
    protected abstract void disconnected(boolean first);

    public void cancel() {
        interrupt();
        try { socket.close(); } catch (IOException ignored) {}
    }

    @Override public void run() {
        try {
            socket.connect(new InetSocketAddress("127.0.0.1", 47683), 2200);
            socket.setSoTimeout(4000);
            socket.setTcpNoDelay(true);
            DataInputStream in = new DataInputStream(socket.getInputStream());
            DataOutputStream out = new DataOutputStream(socket.getOutputStream());
            while (!isInterrupted()) {
                if (in.readInt() != 0x46435331) break; // FCS1
                int size = in.readInt();
                if (size < 203 || size > data.length) break;
                in.readFully(data, 0, size);
                FutureTask<Integer> task = new FutureTask<>(() -> show(data, size, first));
                activity.runOnUiThread(task);
                Integer ack = task.get();
                if (ack == null) break;
                first = false;
                out.writeInt(ack);
            }
        } catch (IOException | InterruptedException | ExecutionException ended) {
            // Closing the socket interrupts either blocking I/O operation.
        } finally {
            try { socket.close(); } catch (IOException ignored) {}
            activity.runOnUiThread(() -> disconnected(first));
        }
    }
}
