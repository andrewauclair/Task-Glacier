package config;

import data.ServerConnection;
import data.Task;
import data.TimeData;
import dialogs.SessionEdit;
import packets.PacketType;
import packets.RequestID;
import packets.TaskInfo;
import packets.UpdateTaskTimes;
import util.Icons;

import javax.swing.*;
import javax.swing.table.AbstractTableModel;
import javax.swing.table.DefaultTableCellRenderer;
import javax.swing.table.TableRowSorter;
import java.awt.*;
import java.time.Instant;
import java.time.ZoneId;
import java.time.format.DateTimeFormatter;
import java.util.ArrayList;
import java.util.List;
import java.util.Optional;

import static taskglacier.MainFrame.mainFrame;

public class Sessions extends JPanel {
    private final Task task;
    SessionTableModel sessionModel = new SessionTableModel();
    JTable sessionTable = new JTable(sessionModel);

    JButton editSession = new JButton(Icons.editIcon16);
    JButton addSession = new JButton(Icons.addIcon16);
    JButton removeSession = new JButton(Icons.removeIcon16);

    TimeEntryTableModel timeEntryModel = new TimeEntryTableModel();
    JTable timeEntryTable = new JTable(timeEntryModel);

    JButton addTimeEntry = new JButton(Icons.addIcon16);
    JButton removeTimeEntry = new JButton(Icons.removeIcon16);

    private JPanel createSessionButtonPanel() {
        JPanel panel = new JPanel(new GridBagLayout());

        GridBagConstraints gbc = new GridBagConstraints();
        gbc.anchor = GridBagConstraints.NORTHWEST;
        gbc.gridx = 0;
        gbc.gridy = 0;
        gbc.insets = new Insets(5, 5, 5, 5);

        panel.add(editSession, gbc);
        gbc.gridy++;
        panel.add(addSession, gbc);
        gbc.gridy++;
        panel.add(removeSession, gbc);
        gbc.gridy++;

        editSession.addActionListener(e -> {
            if (sessionTable.getSelectedRow() != -1) {
                int row = sessionTable.convertRowIndexToModel(sessionTable.getSelectedRow());

                SessionRow session = sessionModel.data.get(row);

                TaskInfo.Session current = new TaskInfo.Session(session.start, session.stop, session.timeEntry);
                // sessions that haven't been added on the server yet don't have an index
                SessionEdit edit = session.added ? new SessionEdit(mainFrame, task.id, current) : new SessionEdit(mainFrame, task.id, current, row);
                edit.setVisible(true);

                // not changed if the dialog was cancelled
                if (!edit.session.startTime.equals(session.start) || !edit.session.stopTime.equals(session.stop)) {
                    session.start = edit.session.startTime;
                    session.stop = edit.session.stopTime;
                    session.modified = true;

                    sessionModel.fireTableRowsUpdated(row, row);
                }
            }
        });

        addSession.addActionListener(e -> {
            SessionEdit add = new SessionEdit(mainFrame, task.id);
            add.setVisible(true);

            // add.session
            if (add.session != null) {
                SessionRow row = new SessionRow();

                row.start = add.session.startTime;
                row.stop = add.session.stopTime;
                row.timeEntry = inheritedTimeEntry();
                row.added = true;

                sessionModel.data.add(row);
                sessionModel.fireTableRowsInserted(sessionModel.data.size() - 1, sessionModel.data.size() - 1);
            }
        });

        removeSession.addActionListener(e -> {
            if (sessionTable.getSelectedRow() == -1) {
                return;
            }

            int row = sessionTable.convertRowIndexToModel(sessionTable.getSelectedRow());
            SessionRow session = sessionModel.data.get(row);

            if (session.stop.isEmpty()) {
                JOptionPane.showMessageDialog(this, "The active session cannot be removed. Stop the task first.", "Active Session", JOptionPane.ERROR_MESSAGE);
                return;
            }

            // the server doesn't know about this one yet
            if (session.added) {
                sessionModel.data.remove(row);
                sessionModel.fireTableRowsDeleted(row, row);
            }
            else {
                session.removed = true;
                sessionModel.fireTableRowsUpdated(row, row);
            }
        });

        return panel;
    }

    private JPanel createTimeEntryButtonPanel() {
        JPanel panel = new JPanel(new GridBagLayout());

        GridBagConstraints gbc = new GridBagConstraints();
        gbc.anchor = GridBagConstraints.NORTHWEST;
        gbc.gridx = 0;
        gbc.gridy = 0;
        gbc.insets = new Insets(5, 5, 5, 5);

        panel.add(addTimeEntry, gbc);
        gbc.gridy++;
        panel.add(removeTimeEntry, gbc);
        gbc.gridy++;

        return panel;
    }

    Sessions(Window parent, Task task) {
        this.task = task;
        setLayout(new GridBagLayout());

        GridBagConstraints gbc = new GridBagConstraints();
        gbc.anchor = GridBagConstraints.NORTHWEST;
        gbc.gridx = 0;
        gbc.gridy = 0;
        gbc.weightx = 1;
        gbc.weighty = 1;
        gbc.fill = GridBagConstraints.BOTH;

        JPanel left = new JPanel(new GridBagLayout());
        left.add(new JScrollPane(sessionTable), gbc);

        JPanel right = new JPanel(new GridBagLayout());
        right.add(new JScrollPane(timeEntryTable), gbc);

        gbc.gridx++;
        gbc.gridheight = 1;
        gbc.weightx = 0;
        gbc.fill = GridBagConstraints.NONE;

        left.add(createSessionButtonPanel(), gbc);
        right.add(createTimeEntryButtonPanel(), gbc);

        gbc.weighty = 0;

        editSession.setEnabled(false);
        removeSession.setEnabled(false);

        addTimeEntry.setEnabled(false);
        removeTimeEntry.setEnabled(false);

        JSplitPane split = new JSplitPane(JSplitPane.VERTICAL_SPLIT);
        split.setResizeWeight(0.75);
        split.setLeftComponent(left);
        split.setRightComponent(right);

        gbc.gridx = 0;
        gbc.gridy = 0;
        gbc.weightx = 1;
        gbc.weighty = 1;
        gbc.fill = GridBagConstraints.BOTH;

        add(split, gbc);

        sessionTable.setDefaultRenderer(Instant.class, new DefaultTableCellRenderer() {
            @Override
            public Component getTableCellRendererComponent(JTable table, Object value, boolean isSelected, boolean hasFocus, int row, int column) {
                JLabel label = (JLabel) super.getTableCellRendererComponent(table, value, isSelected, hasFocus, row, column);

                DateTimeFormatter dateTimeFormatter = DateTimeFormatter.ofPattern("MM/dd/yyyy hh:mm:ss a");

                if (value != null) {
                    label.setText(((Instant) value).atZone(ZoneId.systemDefault()).format(dateTimeFormatter));
                }

                return label;
            }
        });

        // table of sessions, of which has a table of time entries?
        // start time, stop time, time entry
        load();

        sessionTable.setSelectionMode(ListSelectionModel.SINGLE_SELECTION);

        sessionTable.getSelectionModel().addListSelectionListener(e -> {
            editSession.setEnabled(sessionTable.getSelectedRow() != -1);
            removeSession.setEnabled(sessionTable.getSelectedRow() != -1);

            timeEntryModel.data.clear();
            timeEntryModel.fireTableDataChanged();

            addTimeEntry.setEnabled(sessionTable.getSelectedRow() != -1);

            SessionRow session = selectedSession();

            if (session != null) {

                for (TimeData.TimeEntry entry : session.timeEntry) {
                    timeEntryModel.data.add(entry);
                    timeEntryModel.fireTableRowsInserted(timeEntryModel.data.size() - 1, timeEntryModel.data.size() - 1);
                }
            }
        });

        TableRowSorter<SessionTableModel> sorter = new TableRowSorter<>(sessionModel);

        sorter.setRowFilter(new RowFilter<>() {
            @Override
            public boolean include(Entry<? extends SessionTableModel, ? extends Integer> entry) {
                return !entry.getModel().data.get(entry.getIdentifier()).removed;
            }
        });
        sorter.setSortsOnUpdates(true);

        sessionTable.setRowSorter(sorter);

        timeEntryTable.getSelectionModel().addListSelectionListener(e -> {
            removeTimeEntry.setEnabled(timeEntryTable.getSelectedRow() != -1);
        });

        addTimeEntry.addActionListener(e -> {
            TimeData.TimeEntry entry = TimeEntryDialog.display(parent, mainFrame.getTimeData());

            SessionRow session = selectedSession();

            if (entry != null && session != null) {
                session.modified = true;

                boolean found = false;

                int row = 0;
                int sessionRow = 0;

                for (TimeData.TimeEntry timeEntry : session.timeEntry) {
                    if (timeEntry.category.equals(entry.category)) {
                        row = timeEntryModel.data.indexOf(timeEntry);
                        sessionRow = session.timeEntry.indexOf(timeEntry);
                        found = true;

                        break;
                    }
                }

                if (!found) {
                    session.timeEntry.add(entry);
                    timeEntryModel.data.add(entry);
                    timeEntryModel.fireTableRowsInserted(timeEntryModel.data.size() - 1, timeEntryModel.data.size() - 1);
                }
                else {
                    timeEntryModel.data.set(row, entry);
                    session.timeEntry.set(sessionRow, entry);
                    timeEntryModel.fireTableRowsUpdated(row, row);
                }

                // if we have unknown - unknown, remove it
                session.timeEntry.removeIf(timeEntry -> timeEntry.category.id == 0);

                for (int i = 0; i < timeEntryModel.data.size(); i++) {
                    if (timeEntryModel.data.get(i).category.id == 0) {
                        timeEntryModel.data.remove(i);
                        timeEntryModel.fireTableRowsDeleted(i, i);
                        break;
                    }
                }
            }
        });

        removeTimeEntry.addActionListener(e -> {
            SessionRow session = selectedSession();

            if (session == null || timeEntryTable.getSelectedRow() == -1) {
                return;
            }
            session.modified = true;

            TimeData.TimeEntry timeEntry = session.timeEntry.get(timeEntryTable.getSelectedRow());

            TimeData.TimeCode code = inheritedCode(timeEntry.category);

            TimeData.TimeEntry newEntry = new TimeData.TimeEntry(timeEntry.category, code);

            timeEntryModel.data.set(timeEntryTable.getSelectedRow(), newEntry);
            session.timeEntry.set(timeEntryTable.getSelectedRow(), newEntry);

            timeEntryModel.fireTableRowsUpdated(timeEntryTable.getSelectedRow(), timeEntryTable.getSelectedRow());
        });
    }

    // use the code from this task, or from the closest parent that has one for the category
    private TimeData.TimeCode inheritedCode(TimeData.TimeCategory category) {
        for (Task current = task; current != null; current = mainFrame.getTaskModel().getTask(current.parentID)) {
            for (TimeData.TimeEntry entry : current.timeEntry) {
                if (entry.category.equals(category)) {
                    return entry.code;
                }
            }
        }
        return TimeData.TimeCode.unknown();
    }

    // same thing that the server does when starting a task
    private List<TimeData.TimeEntry> inheritedTimeEntry() {
        List<TimeData.TimeEntry> timeEntry = new ArrayList<>();

        for (TimeData.TimeCategory category : mainFrame.getTimeData().getTimeCategories()) {
            timeEntry.add(new TimeData.TimeEntry(category, inheritedCode(category)));
        }
        return timeEntry;
    }

    private SessionRow selectedSession() {
        int row = sessionTable.getSelectedRow();

        return row == -1 ? null : sessionModel.data.get(sessionTable.convertRowIndexToModel(row));
    }

    private void load() {
        sessionModel.data.clear();

        for (TaskInfo.Session session : task.sessions) {
            SessionRow row = new SessionRow();
            row.start = session.startTime;
            row.stop = session.stopTime;
            row.originalStart = session.startTime;
            row.timeEntry = new ArrayList<>(session.timeEntry);

            sessionModel.data.add(row);
        }
        sessionModel.fireTableDataChanged();
    }

    private boolean hasChanges() {
        return sessionModel.data.stream().anyMatch(row -> row.modified || row.added || row.removed);
    }

    // The server has a new version of the task, the rows need to match it because sessions are identified by their index.
    // Skipped if there are changes that haven't been saved, the server will reject them if the sessions don't match.
    void taskUpdated() {
        if (!hasChanges()) {
            load();
        }
    }

    public void save(ServerConnection connection) {
        List<SessionRow> data = sessionModel.data;

        // the server keeps the order of the sessions when editing. the index only changes when removing, and new sessions
        // are always last. remove in reverse order so that the index of the sessions that are left don't change
        for (int i = 0; i < data.size(); i++) {
            SessionRow row = data.get(i);

            if (row.modified && !row.added && !row.removed) {
                sendSession(connection, PacketType.EDIT_TASK_SESSION, i, row.start, row);
            }
        }

        for (int i = data.size() - 1; i >= 0; i--) {
            SessionRow row = data.get(i);

            if (row.removed) {
                // the server only removes the session if the start time matches
                sendSession(connection, PacketType.REMOVE_TASK_SESSION, i, row.originalStart, row);
            }
        }

        for (SessionRow row : data) {
            if (row.added) {
                sendSession(connection, PacketType.ADD_TASK_SESSION, 0, row.start, row);
            }
        }

        // go back to what the server has. we'll be updated as it responds to the changes and never send the same change twice
        load();
    }

    private void sendSession(ServerConnection connection, PacketType type, int index, Instant start, SessionRow row) {
        UpdateTaskTimes update = new UpdateTaskTimes(type, RequestID.nextRequestID(), task.id, index, start, row.stop);
        update.timeEntry = new ArrayList<>(row.timeEntry);

        connection.sendPacket(update);
    }

    public class SessionRow {
        Instant start;
        Optional<Instant> stop;
        public List<TimeData.TimeEntry> timeEntry = new ArrayList<>();

        public boolean modified = false;
        public boolean added = false;
        public boolean removed = false;

        public Instant getStart() {
            return start;
        }

        // start time on the server
        private Instant originalStart;
    }

    class SessionTableModel extends AbstractTableModel {
        public List<SessionRow> data = new ArrayList<>();

        @Override
        public int getRowCount() {
            return data.size();
        }

        @Override
        public String getColumnName(int column) {
            if (column == 0) {
                return "Start";
            }
            return "Stop";
        }

        @Override
        public Class<?> getColumnClass(int columnIndex) {
            return Instant.class;
        }

        @Override
        public int getColumnCount() {
            return 2;
        }

        @Override
        public Object getValueAt(int rowIndex, int columnIndex) {
            SessionRow row = data.get(rowIndex);
            if (columnIndex == 0) {
                return row.start;
            }
            return row.stop.orElse(null);
        }
    }

    class TimeEntryTableModel extends AbstractTableModel {
        public List<TimeData.TimeEntry> data = new ArrayList<>();

        @Override
        public int getRowCount() {
            return data.size();
        }

        @Override
        public String getColumnName(int column) {
            if (column == 0) {
                return "Category";
            }
            return "Code";
        }

        @Override
        public Class<?> getColumnClass(int columnIndex) {
            return String.class;
        }

        @Override
        public int getColumnCount() {
            return 2;
        }

        @Override
        public Object getValueAt(int rowIndex, int columnIndex) {
            TimeData.TimeEntry row = data.get(rowIndex);
            if (columnIndex == 0) {
                if (row.category == null) {
                    return null;
                }
                return row.category.name;
            }
            if (row.code == null) {
                return null;
            }
            return row.code.name;
        }
    }
}
