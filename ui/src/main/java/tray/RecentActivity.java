package tray;

import com.formdev.flatlaf.FlatIconColors;
import com.formdev.flatlaf.extras.FlatSVGIcon;
import data.Task;
import data.TaskModel;
import packets.TaskInfo;
import taskglacier.MainFrame;
import util.Icons;

import javax.swing.*;
import javax.swing.table.DefaultTableModel;
import java.awt.*;
import java.time.LocalDate;
import java.time.ZoneId;
import java.time.format.DateTimeFormatter;
import java.util.Comparator;
import java.util.Objects;
import java.util.TreeSet;

import static taskglacier.MainFrame.mainFrame;

class RecentActivity extends JPanel implements TaskModel.Listener {
    private static final int MAX_AGE_DAYS = 14;

    private TreeSet<History> history = new TreeSet<>(Comparator.comparing((History o) -> o.session.startTime).reversed().thenComparing(o -> o.task.id));
    private DefaultTableModel model = new DefaultTableModel(0, 1) {
        @Override
        public Class<?> getColumnClass(int columnIndex) {
            return History.class;
        }
    };
    private JTable table = new JTable(model);
    private boolean updatePending = false;

    public RecentActivity(MainFrame mainFrame) {
        super(new BorderLayout());

        // build up a history of the last X task changes

        mainFrame.getTaskModel().addListener(this);

        add(new JScrollPane(table));

        table.setRowHeight(table.getRowHeight() * 2);
        table.setDefaultRenderer(History.class, (table, value, isSelected, hasFocus, row, column) -> {
            History history = (History) value;

            JPanel panel = new JPanel(new GridBagLayout());

            GridBagConstraints gbc = new GridBagConstraints();
            gbc.gridx = 0;
            gbc.gridy = 0;

            // icon (pending, active, finished), name, start time - stop time
            JLabel icon = new JLabel();

            switch (history.task.state) {
                case PENDING -> icon.setIcon(Icons.pendingIcon);
                case ACTIVE -> icon.setIcon(Icons.activeIcon);
                case FINISHED -> icon.setIcon(Icons.finishIcon);
            }
            gbc.gridheight = 2;

            panel.add(icon, gbc);

            gbc.gridx++;
            gbc.gridheight = 1;

            int min = Math.min(history.task.name.length(), 55);
            String nameText = history.task.name.substring(0, min);

            if (min != history.task.name.length()) {
                nameText += "...";
            }
            JLabel name = new JLabel(nameText);
            panel.add(name, gbc);
            gbc.gridy++;

            LocalDate today = LocalDate.now(ZoneId.systemDefault());
            LocalDate yesterday = today.minusDays(1);
            LocalDate instantDate = history.session.startTime.atZone(ZoneId.systemDefault()).toLocalDate();

            if (instantDate.equals(today)) {
                DateTimeFormatter dateTimeFormatter = DateTimeFormatter.ofPattern("hh:mm a");

                JLabel start = new JLabel();
                start.setText(history.session.startTime.atZone(ZoneId.systemDefault()).format(dateTimeFormatter));
                panel.add(start, gbc);
                gbc.gridx++;
            }
            else if (instantDate.equals(yesterday)) {
                JLabel start = new JLabel("Yesterday");
                panel.add(start, gbc);
                gbc.gridx++;
            }
            else {
                JLabel start = new JLabel(String.format("%d days ago", instantDate.datesUntil(today).count()));
                panel.add(start, gbc);
                gbc.gridx++;
            }

            return panel;
        });
    }

    private void addSessions(Task task) {
        // the application can be open for weeks, always use the current date
        LocalDate oldest = LocalDate.now(ZoneId.systemDefault()).minusDays(MAX_AGE_DAYS);

        for (TaskInfo.Session session : task.sessions) {
            LocalDate start = session.startTime.atZone(ZoneId.systemDefault()).toLocalDate();

            if (start.isAfter(oldest)) {
                history.add(new History(task, session));
            }
        }
    }

    @Override
    public void addTask(Task task) {
        addSessions(task);

        // configComplete will update once when loading
        if (mainFrame.getTaskModel().isLoaded()) {
            scheduleUpdate();
        }
    }

    @Override
    public void removeTask(Task task) {
        history.removeIf(history1 -> history1.task == task);
        scheduleUpdate();
    }

    @Override
    public void updatedTask(Task task) {
        // sessions can be changed or removed, start over for this task
        history.removeIf(history1 -> history1.task == task);
        addSessions(task);
        scheduleUpdate();
    }

    @Override
    public void configComplete() {
        scheduleUpdate();
    }

    @Override
    public void removeAllTasks() {
        history.clear();
        scheduleUpdate();
    }

    // updates usually come in groups, only update the table once
    private void scheduleUpdate() {
        if (!updatePending) {
            updatePending = true;
            SwingUtilities.invokeLater(() -> {
                updatePending = false;
                update();
            });
        }
    }

    private void update() {
        model.setRowCount(0);

        for (History history1 : history) {
            model.addRow(new Object[]{history1});
        }

        model.fireTableDataChanged();
    }

    private class History {
        Task task;
        TaskInfo.Session session;

        public History(Task task, TaskInfo.Session session) {
            this.task = task;
            this.session = session;
        }

        @Override
        public boolean equals(Object o) {
            if (o == null || getClass() != o.getClass()) {
                return false;
            }
            History history = (History) o;
            return Objects.equals(task, history.task) && Objects.equals(session, history.session);
        }

        @Override
        public int hashCode() {
            return Objects.hash(task, session);
        }
    }
}
