package data;

import dialogs.About;
import dialogs.AddTask;
import dialogs.SessionEdit;
import dialogs.UnspecifiedTask;
import io.github.andrewauclair.moderndocking.Dockable;
import io.github.andrewauclair.moderndocking.app.Docking;
import packets.BugzillaInfo;
import packets.DailyReportMessage;
import packets.ErrorMessage;
import packets.FailureResponse;
import packets.Packet;
import packets.PacketType;
import packets.RequestDailyReport;
import packets.RequestID;
import packets.RequestWeeklyReport;
import packets.TaskInfo;
import packets.TimeEntryData;
import packets.UpdateTaskTimes;
import packets.Version;
import packets.WeeklyReport;
import panels.DailyReportPanel;
import panels.WeeklyReportPanel;
import taskglacier.MainFrame;

import javax.swing.*;
import java.awt.Cursor;
import java.io.BufferedInputStream;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.io.EOFException;
import java.io.IOException;
import java.io.OutputStream;
import java.net.Socket;
import java.nio.ByteBuffer;

public class ServerConnection {
    // smallest packet is the length and packet type
    private static final int MIN_PACKET_SIZE = 8;

    private final Socket socket;
    private final DataInputStream input;
    private final OutputStream output;
    private boolean reportRequestPending = false;

    // not connected to anything, this lets code send packets without checking for a connection first
    public ServerConnection() {
        socket = null;
        input = null;
        output = null;
    }

    public ServerConnection(Socket socket) throws IOException {
        this.socket = socket;
        input = new DataInputStream(new BufferedInputStream(socket.getInputStream()));
        output = socket.getOutputStream();
    }

    // call this from a thread. returns when the connection is closed
    public void run(MainFrame mainFrame) throws IOException {
        while (true) {
            int packetLength;

            try {
                packetLength = input.readInt();
            }
            catch (EOFException e) {
                // server closed the connection
                return;
            }

            if (packetLength < MIN_PACKET_SIZE) {
                throw new IOException("Received packet with invalid length " + packetLength);
            }

            PacketType packetType = PacketType.valueOf(input.readInt());

            byte[] bytes = new byte[packetLength - MIN_PACKET_SIZE];
            input.readFully(bytes);

            SwingUtilities.invokeLater(() -> {
                // ignore anything left over from a connection that has been closed, its tasks have already been removed
                if (mainFrame.getConnection() != this) {
                    return;
                }

                try {
                    handlePacket(mainFrame, packetType, bytes);
                }
                catch (IOException e) {
                    throw new RuntimeException(e);
                }
            });
        }
    }

    private void handlePacket(MainFrame mainFrame, PacketType packetType, byte[] bytes) throws IOException {
        if (packetType == PacketType.VERSION) {
            Version version = Version.parse(new DataInputStream(new ByteArrayInputStream(bytes)));
            About.serverVersion = version.version;
        }
        if (packetType == PacketType.TASK_INFO) {
            if (!mainFrame.getTaskModel().isLoaded() && mainFrame.getCursor().getType() != Cursor.WAIT_CURSOR) {
                mainFrame.setCursor(Cursor.getPredefinedCursor(Cursor.WAIT_CURSOR));
            }

            TaskInfo info = TaskInfo.parse(new DataInputStream(new ByteArrayInputStream(bytes)));
            mainFrame.getTaskModel().receiveInfo(info);

            if (info.newTask && UnspecifiedTask.openInstance != null) {
                UnspecifiedTask.openInstance.setSelectedTask(info.taskID);
            }
        }
        else if (packetType == PacketType.REQUEST_CONFIGURATION_COMPLETE) {
            MainFrame.restoreLayout();
            mainFrame.getTaskModel().configurationComplete();
            mainFrame.setCursor(Cursor.getDefaultCursor());
        }
        else if (packetType == PacketType.UNSPECIFIED_TASK_ACTIVE) {
            mainFrame.unspecifiedTaskActive();
        }
        else if (packetType == PacketType.BUGZILLA_INFO) {
            BugzillaInfo info = BugzillaInfo.parse(new DataInputStream(new ByteArrayInputStream(bytes)));
            MainFrame.bugzillaInfo.put(info.name, info);
        }
        else if (packetType == PacketType.DAILY_REPORT) {
            DailyReportMessage dailyReport = DailyReportMessage.parse(new DataInputStream(new ByteArrayInputStream(bytes)));
            mainFrame.receivedDailyReport(dailyReport);
        }
        else if (packetType == PacketType.WEEKLY_REPORT) {
            WeeklyReport report = WeeklyReport.parse(new DataInputStream(new ByteArrayInputStream(bytes)));
            mainFrame.receivedWeeklyReport(report);
        }
        else if (packetType == PacketType.TIME_ENTRY_DATA) {
            TimeEntryData message = TimeEntryData.parse(new DataInputStream(new ByteArrayInputStream(bytes)));
            mainFrame.getTimeData().processPacket(message);
        }
        else if (packetType == PacketType.FAILURE_RESPONSE) {
            FailureResponse failure = FailureResponse.parse(new DataInputStream((new ByteArrayInputStream(bytes))));

            // only the dialog that sent the request should handle the failure
            if (AddTask.openInstance != null && AddTask.activeRequests.contains(failure.requestID)) {
                AddTask.openInstance.failureResponse(failure.requestID, failure.message);
            }
            else if (SessionEdit.openInstance != null && SessionEdit.requestID == failure.requestID) {
                SessionEdit.openInstance.failureResponse(failure.message);
            }
            else {
                JOptionPane.showMessageDialog(mainFrame, failure.message, "Failure", JOptionPane.ERROR_MESSAGE);
            }
        }
        else if (packetType == PacketType.SUCCESS_RESPONSE) {
            int requestID = ByteBuffer.wrap(bytes, 0, 4).getInt();

            if (AddTask.openInstance != null && AddTask.activeRequests.contains(requestID)) {
                AddTask.activeRequests.remove((Integer) requestID);

                if (AddTask.activeRequests.isEmpty()) {
                    AddTask.openInstance.close();
                }
            }
            if (UnspecifiedTask.openInstance != null && UnspecifiedTask.requestID == requestID) {
                mainFrame.unspecifiedTaskStopped();
            }
            if (SessionEdit.openInstance != null && SessionEdit.requestID == requestID) {
                SessionEdit.openInstance.successResponse();
            }
        }
        else if (packetType == PacketType.ERROR_MESSAGE) {
            ErrorMessage error = ErrorMessage.parse(new DataInputStream((new ByteArrayInputStream(bytes))));
            JOptionPane.showMessageDialog(mainFrame, error.message, "Error", JOptionPane.ERROR_MESSAGE);
        }
    }

    public void close() {
        try {
            if (socket != null) {
                socket.close();
            }
        }
        catch (IOException ignored) {
        }
    }

    // force all daily and weekly reports to refresh
    // this ensures they are accurate in the case that we have changed session times or time entry
    private void requestReports() {
        reportRequestPending = false;

        for (Dockable dockable : Docking.getDockables()) {
            if (!Docking.isDocked(dockable)) {
                continue;
            }
            if (dockable instanceof DailyReportPanel dailyReport) {
                RequestDailyReport request = new RequestDailyReport(RequestID.nextRequestID());
                request.month = dailyReport.getMonth();
                request.day = dailyReport.getDay();
                request.year = dailyReport.getYear();

                sendPacket(request);
            }
            else if (dockable instanceof WeeklyReportPanel weeklyReport) {
                RequestWeeklyReport request = new RequestWeeklyReport(RequestID.nextRequestID());
                request.month = weeklyReport.getMonth();
                request.day = weeklyReport.getDay();
                request.year = weeklyReport.getYear();

                sendPacket(request);
            }
        }
    }

    private static boolean changesReports(Packet packet) {
        return switch (packet.type()) {
            case START_TASK, STOP_TASK, FINISH_TASK, UPDATE_TASK, MOVE_TASK, STOP_UNSPECIFIED_TASK, TIME_ENTRY_MODIFY, REMOVE_TASK_SESSION -> true;
            case ADD_TASK_SESSION, EDIT_TASK_SESSION -> !((UpdateTaskTimes) packet).checkForOverlap;
            default -> false;
        };
    }

    public boolean sendPacket(Packet packet) {
        if (output == null) {
            JOptionPane.showMessageDialog(MainFrame.mainFrame, "Not connected to the server. The change was not saved.", "Not Connected", JOptionPane.ERROR_MESSAGE);
            return false;
        }

        try {
            ByteArrayOutputStream body = new ByteArrayOutputStream();
            packet.writeToOutput(new DataOutputStream(body));

            // Write the entire packet at once. With several small writes the operating system waits for the server to
            // acknowledge the first one before it sends the rest, which adds a delay to every request.
            ByteArrayOutputStream bytes = new ByteArrayOutputStream();
            DataOutputStream packetOutput = new DataOutputStream(bytes);
            packetOutput.writeInt(body.size() + MIN_PACKET_SIZE);
            packetOutput.writeInt(packet.type().value());
            body.writeTo(packetOutput);

            bytes.writeTo(output);
            output.flush();
        }
        catch (IOException e) {
            MainFrame.mainFrame.connectionLost(this, e.getMessage());
            return false;
        }

        // wait until everything for the current event has been sent, there's no reason to request the reports more than once
        if (changesReports(packet) && !reportRequestPending) {
            reportRequestPending = true;
            SwingUtilities.invokeLater(() -> {
                if (MainFrame.mainFrame.getConnection() == this) {
                    requestReports();
                }
            });
        }
        return true;
    }
}
