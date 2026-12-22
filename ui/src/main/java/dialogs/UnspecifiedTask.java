package dialogs;

import com.formdev.flatlaf.FlatClientProperties;
import com.formdev.flatlaf.extras.FlatSVGIcon;
import data.Task;
import packets.PacketType;
import packets.RequestID;
import packets.TaskStateChange;
import taskglacier.MainFrame;
import util.Icons;
import util.LabeledComponent;

import javax.swing.*;
import javax.swing.text.AbstractDocument;
import java.awt.*;
import java.awt.event.KeyAdapter;
import java.awt.event.KeyEvent;

import static taskglacier.MainFrame.mainFrame;

public class UnspecifiedTask extends JDialog {
    public static UnspecifiedTask openInstance = null;

    public static int requestID = 0;
    private final JTextField taskID = new JTextField(6);
    private final JButton done = new JButton("Done");

    public UnspecifiedTask(MainFrame mainFrame) {
        super(mainFrame);

        openInstance = this;

        setModalityType(ModalityType.APPLICATION_MODAL);
        setDefaultCloseOperation(WindowConstants.DISPOSE_ON_CLOSE);

        setTitle("Unspecified Task");

        JButton create = new JButton("Create New Task...");

        create.addActionListener(e -> {
            AddTask add = new AddTask(mainFrame, this, 0, false);
            add.setVisible(true);
        });

        JToolBar toolBar = new JToolBar();
        JButton search = new JButton(Icons.searchIcon);

        toolBar.add(search);

        taskID.putClientProperty(FlatClientProperties.TEXT_FIELD_TRAILING_COMPONENT, toolBar);

        setLayout(new GridBagLayout());

        GridBagConstraints gbc = new GridBagConstraints();
        gbc.anchor = GridBagConstraints.NORTHWEST;
        gbc.insets = new Insets(5, 5, 5, 5);
        gbc.gridx = 0;
        gbc.gridy = 0;
        gbc.weightx = 1;
        gbc.weighty = 0;

        ((AbstractDocument) taskID.getDocument()).setDocumentFilter(new TaskIDFilter());

        add(new LabeledComponent("Task ID", taskID), gbc);
        gbc.gridy++;

        add(create, gbc);
        gbc.gridy++;

        done.setEnabled(false);

        search.addActionListener(e -> {
            int id = 0;
            try {
                id = Integer.parseInt(taskID.getText());
            }
            catch (NumberFormatException ignore) {
            }

            Task selectedParent = mainFrame.getTaskModel().getTask(id);
            TaskPicker picker = new TaskPicker(mainFrame, selectedParent);
            picker.setVisible(true);

            if (picker.task != null) {
                taskID.setText(String.valueOf(picker.task.id));
                taskID.setToolTipText(picker.task.name);

                done.setEnabled(true);
            }
        });

        taskID.addKeyListener(new KeyAdapter() {
            @Override
            public void keyReleased(KeyEvent e) {
                done.setEnabled(!taskID.getText().isEmpty());
            }
        });

        done.addActionListener(e -> {
            RequestID requestID = RequestID.nextRequestID();
            UnspecifiedTask.requestID = requestID.getId();

            TaskStateChange change = new TaskStateChange(requestID);
            change.packetType = PacketType.STOP_UNSPECIFIED_TASK;
            change.taskID = Integer.parseInt(taskID.getText());

            // the dialog is closed when the server responds with success. if it fails, a different task can be selected
            mainFrame.getConnection().sendPacket(change);
        });
        add(done, gbc);

        pack();

        // center on the main frame
        setLocationRelativeTo(mainFrame);
    }

    @Override
    public void dispose() {
        if (openInstance == this) {
            requestID = 0;
            openInstance = null;
        }
        super.dispose();
    }

    public void setSelectedTask(int taskID) {
        Task task = mainFrame.getTaskModel().getTask(taskID);

        if (task == null) {
            return;
        }

        this.taskID.setText(String.valueOf(task.id));
        this.taskID.setToolTipText(task.name);

        done.setEnabled(true);
    }
}
