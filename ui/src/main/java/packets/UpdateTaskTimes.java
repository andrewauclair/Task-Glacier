package packets;

import data.TimeData;

import java.io.DataOutputStream;
import java.io.IOException;
import java.time.Instant;
import java.util.ArrayList;
import java.util.List;
import java.util.Optional;

public class UpdateTaskTimes extends RequestPacket {
    PacketType type;
    int taskID;

    public int sessionIndex;

    Instant start;
    Optional<Instant> stop;

    public boolean checkForOverlap = false;

    // when empty, the server uses the time entry of the task for new sessions and doesn't change it for existing sessions
    public List<TimeData.TimeEntry> timeEntry = new ArrayList<>();

    public UpdateTaskTimes(PacketType type, RequestID requestID, int taskID, int sessionIndex, Instant start, Optional<Instant> stop) {
        super(requestID);

        this.type = type;
        this.taskID = taskID;
        this.sessionIndex = sessionIndex;
        this.start = start;
        this.stop = stop;
    }

    @Override
    public PacketType type() {
        return type;
    }

    @Override
    public void writeToOutput(DataOutputStream output) throws IOException {
        super.writeToOutput(output);

        output.writeInt(taskID);
        output.writeInt(sessionIndex);
        output.writeLong(start.toEpochMilli());
        output.writeByte(stop.isPresent() ? 1 : 0);
        output.writeLong(stop.orElse(Instant.ofEpochMilli(0)).toEpochMilli());
        output.writeByte(checkForOverlap ? 1 : 0);

        output.writeInt(timeEntry.size());

        for (TimeData.TimeEntry entry : timeEntry) {
            output.writeInt(entry.category.id);
            output.writeInt(entry.code.id);
        }
    }
}
