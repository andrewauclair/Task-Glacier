package packets;

import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;

public interface Packet {
    static void writeString(DataOutputStream output, String str) throws IOException {
        // the length is the number of bytes, NOT the number of characters. they're only the same for ASCII
        byte[] bytes = str.getBytes(StandardCharsets.UTF_8);
        int length = Math.min(bytes.length, Short.MAX_VALUE);

        output.writeShort(length);
        output.write(bytes, 0, length);
    }

    static String parseString(DataInputStream input) throws IOException {
        int chars = input.readShort(); // string length
        byte[] bytes = input.readNBytes(chars);
        return new String(bytes, StandardCharsets.UTF_8);
    }

    PacketType type();

    void writeToOutput(DataOutputStream output) throws IOException;
}
