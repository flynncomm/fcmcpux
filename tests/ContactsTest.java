import com.flynncomm.fcmcpux.studio.Contacts;

/** Exercise Studio input on the host JVM, without Android or a device. */
public final class ContactsTest {
    public static void main(String[] args) {
        Contacts contacts = new Contacts();
        contacts.set(10, 20, true);
        contacts.set(12, 26, false);
        contacts.set(15, 30, true);
        contacts.cancel();
        if (contacts.sample() != 0x800a0014 || contacts.sample() != 0x000c001a || contacts.pending())
            throw new AssertionError("Lost completed tap");
        contacts.set(1199, 539, true);
        if (contacts.sample() >= 0) throw new AssertionError("Lost press");
        contacts.cancel();
        if (contacts.sample() != Contacts.CANCEL || contacts.sample() != 0)
            throw new AssertionError("Cancellation became a release");
        for (int i = 0; i < 24; ++i) {
            contacts.set(i, 0, true);
            contacts.set(i, 1, false);
        }
        for (int i = 0; i < 8; ++i)
            if (contacts.sample() != (0x80000000 | i<<16) || contacts.sample() != (i<<16 | 1))
                throw new AssertionError("Lost gesture edge");
        if (contacts.pending() || contacts.sample() < 0) throw new AssertionError("Stuck press");
        System.out.println("PASS: Android short taps, cancellation and bounded input queue");
    }
}
