package panels;

import data.Task;
import data.TaskModel;
import data.TaskState;

import javax.swing.*;
import java.awt.*;
import java.util.ArrayList;
import java.util.List;

import static taskglacier.MainFrame.mainFrame;

public class StatusBar extends JPanel implements TaskModel.Listener {
    private final JLabel activeTaskDisplay = new JLabel("No Active Task");
    private Task activeTask = null;
    private boolean connected = false;

    public StatusBar() {
        super(new GridBagLayout());

        GridBagConstraints gbc = new GridBagConstraints();
        gbc.gridx = 0;
        gbc.gridy = 0;

        add(activeTaskDisplay, gbc);
    }

    public void setConnected(boolean connected) {
        this.connected = connected;
        updateDisplay(mainFrame.getTaskModel());
    }

    private void updateDisplay(TaskModel taskModel) {
        activeTaskDisplay.setForeground(connected ? null : Color.RED);

        if (!connected) {
            activeTaskDisplay.setText("Not Connected - Changes Can't Be Saved");
        }
        else if (activeTask != null) {
            List<String> parents = new ArrayList<>();

            StringBuilder text = new StringBuilder();

            int parentID = activeTask.parentID;

            while (parentID != 0) {
                Task task = taskModel.getTask(parentID);

                if (task == null) {
                    break;
                }
                parents.add(0, task.name);

                parentID = task.parentID;
            }
            for (String parent : parents) {
                text.append(parent);
                text.append(" / ");
            }
            text.append(activeTask.name);

            activeTaskDisplay.setText(text.toString());
        }
        else {
            activeTaskDisplay.setText("No Active Task");
        }
    }

    @Override
    public void addTask(Task task) {
        // a new task could be the active task, if I decide to implement it that way
        if (task.state == TaskState.ACTIVE) {
            activeTask = task;
            updateDisplay(mainFrame.getTaskModel());
        }
    }

    @Override
    public void removeTask(Task task) {
        // don't care here. we don't maintain a tree
    }

    @Override
    public void updatedTask(Task task) {
        if (task == activeTask && task.state != TaskState.ACTIVE) {
            activeTask = null;
            updateDisplay(mainFrame.getTaskModel());
        }
        else if (task.state == TaskState.ACTIVE) {
            activeTask = task;
            updateDisplay(mainFrame.getTaskModel());
        }
    }
    
    @Override
    public void configComplete() {
    }

    @Override
    public void removeAllTasks() {
        activeTask = null;
        updateDisplay(mainFrame.getTaskModel());
    }
}
