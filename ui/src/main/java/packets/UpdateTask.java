package packets;

import data.Task;
import data.TaskState;
import data.TimeData;

import java.io.DataOutputStream;
import java.io.IOException;
import java.util.ArrayList;
import java.util.List;

public class UpdateTask extends RequestPacket {
    private final int taskID;
    public int parentID;
    public String name;
    public TaskState state;
    public int indexInParent;
    public boolean serverControlled;
    public boolean locked;
    public List<TimeData.TimeEntry> timeEntry;
    private final List<String> labels;

    // The server applies everything in this packet to the task. Always start from the current values of the task and
    // then change what needs to change, otherwise something like moving a task would also remove its time entry.
    public UpdateTask(RequestID requestID, Task task) {
        super(requestID);

        taskID = task.id;
        parentID = task.parentID;
        name = task.name;
        state = task.state;
        indexInParent = task.indexInParent;
        serverControlled = task.serverControlled;
        locked = task.locked;
        timeEntry = new ArrayList<>(task.timeEntry);
        labels = new ArrayList<>(task.labels);
    }

    @Override
    public PacketType type() {
        return PacketType.UPDATE_TASK;
    }

    public void writeToOutput(DataOutputStream output) throws IOException {
        super.writeToOutput(output);

        output.writeInt(taskID);
        output.writeInt(parentID);
        output.writeInt(state.ordinal());
        output.writeInt(indexInParent);
        output.writeByte(serverControlled ? 1 : 0);
        output.writeByte(locked ? 1 : 0);
        Packet.writeString(output, name);

        output.writeInt(labels.size());

        for (String label : labels) {
            Packet.writeString(output, label);
        }

        output.writeInt(timeEntry.size());

        for (TimeData.TimeEntry entry : timeEntry) {
            output.writeInt(entry.category.id);
            output.writeInt(entry.code.id);
        }
    }
}
