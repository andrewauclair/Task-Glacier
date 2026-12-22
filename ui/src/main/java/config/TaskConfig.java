package config;

import data.Task;
import data.TaskModel;
import packets.RequestID;
import packets.UpdateTask;
import taskglacier.MainFrame;

import javax.swing.*;
import javax.swing.table.DefaultTableModel;
import java.awt.*;
import java.awt.event.ActionEvent;
import java.awt.event.KeyEvent;
import java.util.function.BooleanSupplier;

public class TaskConfig extends JDialog {
    public final Sessions sessions;
    private final TaskModel.Listener taskListener;

    public TaskConfig(MainFrame mainFrame, Window parent, Task task) {
        super(parent);

        setModalityType(ModalityType.APPLICATION_MODAL);
        setDefaultCloseOperation(WindowConstants.DISPOSE_ON_CLOSE);

        KeyStroke ESCAPE_KEY = KeyStroke.getKeyStroke(KeyEvent.VK_ESCAPE, 0);

        InputMap inputMap = ((JComponent) getContentPane()).getInputMap(JComponent.WHEN_IN_FOCUSED_WINDOW);
        ActionMap actionMap = ((JComponent) getContentPane()).getActionMap();

        inputMap.put(ESCAPE_KEY, "escape");
        actionMap.put("escape", new AbstractAction() {
            @Override
            public void actionPerformed(ActionEvent e) {
                TaskConfig.this.dispose();
            }
        });

        setLayout(new GridBagLayout());

        setTitle("Task Configuration - " + task.name);

        DefaultTableModel model = new DefaultTableModel(0, 1);
        model.addRow(new Object[]{"General"});
        model.addRow(new Object[]{"Labels"});
        model.addRow(new Object[]{"Sessions"});
        model.addRow(new Object[]{"Time Entry"});

        JTable list = new JTable(model);
        list.setTableHeader(null);

        JPanel foo = new JPanel(new BorderLayout());
        JSplitPane split = new JSplitPane();
        split.setLeftComponent(new JScrollPane(list));

        CardLayout layout = new CardLayout();
        JPanel stack = new JPanel(layout);

        stack.add(new JPanel(), "");
        General general = new General(task);
        stack.add(general, "General");
        stack.add(new Labels(task), "Labels");
        sessions = new Sessions(parent, task);
        stack.add(sessions, "Sessions");
        TimeEntry timeEntry = new TimeEntry(this, mainFrame, task);
        stack.add(timeEntry, "Time Entry");
        split.setRightComponent(stack);

        layout.show(stack, "General");

        SwingUtilities.invokeLater(() -> {
            split.setDividerLocation(0.3);
            list.setRowSelectionInterval(0, 0);
        });

        list.setSelectionMode(ListSelectionModel.SINGLE_SELECTION);

        list.getSelectionModel().addListSelectionListener(e -> {
            if (e.getValueIsAdjusting()) {
                return;
            }
            String name = list.getSelectedRow() != -1 ? (String) model.getValueAt(list.getSelectedRow(), 0) : "";

            layout.show(stack, name);
        });

        foo.add(split);

        GridBagConstraints gbc = new GridBagConstraints();
        gbc.gridy = 0;
        gbc.gridx = 0;
        gbc.weightx = 1;
        gbc.weighty = 1;
        gbc.fill = GridBagConstraints.BOTH;
        gbc.insets = new Insets(5, 5, 5, 5);

        add(foo, gbc);

        gbc.gridy++;
        gbc.weighty = 0;
        gbc.anchor = GridBagConstraints.SOUTHEAST;
        gbc.fill = GridBagConstraints.NONE;

        JButton ok = new JButton("OK");
        JButton cancel = new JButton("Cancel");
        JButton apply = new JButton("Apply");

        JPanel buttons = new JPanel(new FlowLayout(FlowLayout.RIGHT, 5, 0));
        buttons.add(ok);
        buttons.add(cancel);
        buttons.add(apply);

        add(buttons, gbc);

        BooleanSupplier saveAction = () -> {
            // changes from the sessions below would fail for the same reason
            if (!mainFrame.isConnected()) {
                JOptionPane.showMessageDialog(this, "Not connected to the server. Nothing was saved.", "Not Connected", JOptionPane.ERROR_MESSAGE);
                return false;
            }

            if (general.hasChanges() || timeEntry.hasChanges()) {
                UpdateTask update = new UpdateTask(RequestID.nextRequestID(), task);

                general.save(update);
                timeEntry.save(update);

                mainFrame.getConnection().sendPacket(update);
            }

            sessions.save(mainFrame.getConnection());

            return true;
        };

        ok.addActionListener(e -> {
            if (general.verify() && saveAction.getAsBoolean()) {
                dispose();
            }
        });
        cancel.addActionListener(e -> dispose());
        apply.addActionListener(e -> {
            if (general.verify()) {
                saveAction.getAsBoolean();
            }
        });

        taskListener = new TaskModel.Listener() {
            @Override
            public void addTask(Task added) {
            }

            @Override
            public void updatedTask(Task updated) {
                if (updated == task) {
                    sessions.taskUpdated();
                }
            }

            @Override
            public void removeTask(Task removed) {
            }

            @Override
            public void configComplete() {
            }

            @Override
            public void removeAllTasks() {
            }
        };
        mainFrame.getTaskModel().addListener(taskListener);

        setSize(550, 400);

        // center on the main frame
        setLocationRelativeTo(mainFrame);
    }

    @Override
    public void dispose() {
        MainFrame.mainFrame.getTaskModel().removeListener(taskListener);

        super.dispose();
    }
}
