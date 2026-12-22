package tree;

import config.TaskConfig;
import data.Task;
import data.TaskModel;
import data.TaskState;
import dialogs.AddTask;
import io.github.andrewauclair.moderndocking.DockingRegion;
import io.github.andrewauclair.moderndocking.app.Docking;
import net.byteseek.swing.treetable.TreeTableHeaderRenderer;
import net.byteseek.swing.treetable.TreeTableModel;
import net.byteseek.swing.treetable.TreeUtils;
import packets.Basic;
import packets.PacketType;
import packets.RequestID;
import packets.TaskStateChange;
import packets.UpdateTask;
import panels.TasksList;
import taskglacier.MainFrame;

import javax.swing.*;
import javax.swing.event.ListSelectionListener;
import javax.swing.tree.DefaultMutableTreeNode;
import javax.swing.tree.DefaultTreeModel;
import javax.swing.tree.TreeNode;
import java.awt.*;
import java.awt.datatransfer.StringSelection;
import java.awt.datatransfer.Transferable;
import java.awt.event.MouseAdapter;
import java.awt.event.MouseEvent;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Enumeration;
import java.util.List;
import java.util.function.Predicate;

/**
 * A tree table that can hold tasks. Reusable for the tasks list, system tray search, reports, and task selector
 */
public class TaskTreeTable extends JTable implements TaskModel.Listener {
    private int taskID = 0;
    private MainFrame mainFrame;
    private DefaultMutableTreeNode rootNode;
    private TreeTableModel treeTableModel;
    private boolean refreshPending = false;
    private DefaultTreeModel treeModel;

    public TaskTreeTable(MainFrame mainFrame, Task root, int taskID, boolean onlyStateConfigure, boolean readOnly, int selectionMode) {
        // the tasks are added by the task model once it's loaded
        rootNode = new DefaultMutableTreeNode(root);

        this.mainFrame = mainFrame;

        this.taskID = taskID;

        mainFrame.getTaskModel().addListener(this);

        setSelectionMode(selectionMode);
        setDragEnabled(!readOnly);
        setDropMode(DropMode.ON_OR_INSERT_ROWS);
        setTransferHandler(new TaskTransferHandler());

        treeTableModel = createTreeTableModel(rootNode);
        treeModel = createTreeModel(rootNode);

        treeTableModel.setNodeFilter(treeNode -> {
            // never filter the root. we keep it hidden
            if (treeNode == rootNode) {
                return false;
            }
            Task obj = TreeUtils.getUserObject(treeNode);
            return obj.state == TaskState.FINISHED;
        });

        JMenuItem add = new JMenuItem("Add Task...");
        JMenuItem addSubTask = new JMenuItem("Add Sub-Task...");
        JMenuItem start = new JMenuItem("Start");
        JMenuItem startStopActive = new JMenuItem("Start (Stop Active)");
        JMenuItem startFinishActive = new JMenuItem("Start (Finish Active)");
        JMenuItem stop = new JMenuItem("Stop");
        JMenuItem finish = new JMenuItem("Finish");
        JMenuItem openInNewWindow = new JMenuItem("Open in New List");
        JMenuItem config = new JMenuItem("Configure...");

        config.addActionListener(e -> {
            int selectedRow = getSelectedRow();

            if (selectedRow == -1) {
                return;
            }

            Task task = (Task) ((DefaultMutableTreeNode) treeTableModel.getNodeAtTableRow(selectedRow)).getUserObject();

            if (!mainFrame.isVisible()) {
                mainFrame.setVisible(true);
            }
            TaskConfig dialog = new TaskConfig(mainFrame, mainFrame, task);
            dialog.setVisible(true);
        });

        start.addActionListener(e -> changeTaskState(PacketType.START_TASK));
        startStopActive.addActionListener(e -> changeTaskState(PacketType.START_TASK));
        startFinishActive.addActionListener(e -> {
            finishActiveTask();
            changeTaskState(PacketType.START_TASK);
        });
        stop.addActionListener(e -> changeTaskState(PacketType.STOP_TASK));
        finish.addActionListener(e -> changeTaskState(PacketType.FINISH_TASK));

        add.addActionListener(e -> new AddTask(mainFrame, mainFrame, 0, false).setVisible(true));

        addSubTask.addActionListener(e -> {
            int selectedRow = getSelectedRow();

            if (selectedRow == -1) {
                return;
            }

            Task task = (Task) ((DefaultMutableTreeNode) treeTableModel.getNodeAtTableRow(selectedRow)).getUserObject();

            new AddTask(mainFrame, mainFrame, task.id, false).setVisible(true);
        });

        openInNewWindow.addActionListener(e -> {
            int selectedRow = getSelectedRow();

            if (selectedRow == -1) {
                return;
            }

            Task task = (Task) ((DefaultMutableTreeNode) treeTableModel.getNodeAtTableRow(selectedRow)).getUserObject();

            if (!Docking.isDockableRegistered("task-list-" + task.id)) {
                TasksList newList = new TasksList(mainFrame, task);
//                Docking.dock(newList, TasksList.this, DockingRegion.CENTER);
                Docking.dock(newList, "tasks", DockingRegion.CENTER);
            }
            else {
                Docking.display("task-list-" + task.id);
            }
        });

        if (!readOnly) {
            addMouseListener(new MouseAdapter() {
                @Override
                public void mouseClicked(MouseEvent e) {
                    if (SwingUtilities.isRightMouseButton(e)) {
                        int selectedRow = getSelectedRow();

                        JPopupMenu contextMenu = new JPopupMenu();

                        if (selectedRow == -1) {
                            contextMenu.add(add);
                            contextMenu.show(TaskTreeTable.this, e.getX(), e.getY());
                            return;
                        }

                        contextMenu.add(config);


                        if (mainFrame.getTaskModel().getActiveTaskID().isPresent() &&
                                !mainFrame.getTaskModel().taskHasNonFinishedChildren(mainFrame.getTaskModel().getActiveTaskID().get()) &&
                                !mainFrame.getTaskModel().getTask(mainFrame.getTaskModel().getActiveTaskID().get()).locked) {
                            contextMenu.add(startStopActive);
                            contextMenu.add(stop);
                            contextMenu.add(startFinishActive);
                            contextMenu.add(finish);
                        }
                        else {
                            contextMenu.add(start);
                            contextMenu.add(stop);
                            contextMenu.add(finish);
                        }

                        if (!onlyStateConfigure) {
                            contextMenu.addSeparator();
                            contextMenu.add(addSubTask);

                            TreeNode node = treeTableModel.getNodeAtTableRow(selectedRow);
                            Task task = (Task) ((DefaultMutableTreeNode) node).getUserObject();

                            startStopActive.setEnabled(task.state == TaskState.PENDING);
                            startFinishActive.setEnabled(task.state == TaskState.PENDING);
                            stop.setEnabled(task.state == TaskState.ACTIVE);
                            finish.setEnabled(task.state != TaskState.FINISHED && !mainFrame.getTaskModel().taskHasNonFinishedChildren(task.id) && !task.locked && !task.serverControlled);

                            // task has subtasks, allow an option to open it in a new panel
                            if (node.getChildCount() != 0) {
                                contextMenu.addSeparator();
                                contextMenu.add(openInNewWindow);
                            }
                        }

                        contextMenu.show(TaskTreeTable.this, e.getX(), e.getY());
                    }
                    else if (e.getClickCount() == 2 && SwingUtilities.isLeftMouseButton(e)) {
                        config.doClick();
                    }
                }
            });
        }
    }

    public void addListSelectionListener(ListSelectionListener listener) {
        getSelectionModel().addListSelectionListener(listener);
    }

    public void setNodeFilter(final Predicate<TreeNode> filterPredicate) {
        treeTableModel.setNodeFilter(treeNode -> {
            // never filter the root. we keep it hidden
            if (treeNode == rootNode) {
                return false;
            }
            return filterPredicate.test(treeNode);
        });
    }

    public void expand() {
        treeTableModel.expandTree();
    }

    private void finishActiveTask() {
        if (mainFrame.isConnected()) {
            TaskStateChange change = new TaskStateChange(RequestID.nextRequestID());
            change.packetType = PacketType.FINISH_TASK;
            change.taskID = mainFrame.getTaskModel().getActiveTaskID().get();
            mainFrame.getConnection().sendPacket(change);
        }
    }

    private void changeTaskState(PacketType type) {
        int selectedRow = getSelectedRow();

        if (selectedRow == -1) {
            return;
        }

        Task task = (Task) ((DefaultMutableTreeNode) treeTableModel.getNodeAtTableRow(selectedRow)).getUserObject();

        if (mainFrame.isConnected()) {
            TaskStateChange change = new TaskStateChange(RequestID.nextRequestID());
            change.packetType = type;
            change.taskID = task.id;
            mainFrame.getConnection().sendPacket(change);
        }
    }

    private boolean childrenHaveMatch(Task obj, String text) {
        for (Task child : obj.children) {
            if (childrenHaveMatch(child, text)) {
                return true;
            }
        }
        if (obj.name.toLowerCase().contains(text.toLowerCase())) {
            return true;
        }
        return false;
    }

    private DefaultTreeModel createTreeModel(TreeNode rootNode) {
        DefaultTreeModel model = new DefaultTreeModel(rootNode);
        model.addTreeModelListener(treeTableModel);
        return model;
    }

    private TreeTableModel createTreeTableModel(TreeNode rootNode) {
        TreeTableModel localTreeTableModel = new TaskTreeTableModel(rootNode, false);

        TreeTableHeaderRenderer renderer = new TreeTableHeaderRenderer();
//        renderer.setShowNumber(true); // true is default, this code is just for testing the false option.

        localTreeTableModel.bindTable(this, renderer);
        return localTreeTableModel;
    }

    // only shows as having children when there are children that aren't filtered
    private class TaskNode extends DefaultMutableTreeNode {
        TaskNode(Task task) {
            super(task);
        }

        @Override
        public boolean getAllowsChildren() {
            Enumeration<TreeNode> children = children();

            while (children.hasMoreElements()) {
                if (!treeTableModel.isFiltered(children.nextElement())) {
                    return true;
                }
            }
            return false;
        }
    }

    public void stopListening() {
        mainFrame.getTaskModel().removeListener(this);
    }

    @Override
    public void addTask(Task task) {
        DefaultMutableTreeNode parent = findTaskNode(rootNode, task.parentID);

        if (parent == null || findChildNode(parent, task) != null) {
            return;
        }

        // expand the parent for the first task, otherwise the new task wouldn't be displayed
        boolean expand = parent == rootNode || !parent.getAllowsChildren();

        treeModel.insertNodeInto(new TaskNode(task), parent, 0);

        if (expand) {
            treeTableModel.expandNode(parent);
        }
        scheduleRefresh();
    }

    @Override
    public void removeTask(Task task) {
        DefaultMutableTreeNode node = findTaskNode(rootNode, task.id);

        if (node != null && node.getParent() != null) {
            treeModel.removeNodeFromParent(node);
            scheduleRefresh();
        }
    }

    @Override
    public void updatedTask(Task task) {
        scheduleRefresh();
    }

    // Changing a task can change which tasks are filtered, including the parents of the task when searching, and where the
    // task is sorted. Updating the entire table is simple and always correct. Changes usually come in groups, so
    // wait for all of them and update once.
    private void scheduleRefresh() {
        if (!refreshPending) {
            refreshPending = true;
            SwingUtilities.invokeLater(() -> {
                refreshPending = false;
                refresh();
            });
        }
    }

    private void refresh() {
        List<TreeNode> selected = new ArrayList<>();

        for (int row : getSelectedRows()) {
            selected.add(treeTableModel.getNodeAtTableRow(row));
        }

        getSelectionModel().setValueIsAdjusting(true);

        treeTableModel.refreshTree();

        for (TreeNode node : selected) {
            int index = node == null || !treeTableModel.isVisible(node) ? -1 : treeTableModel.getModelIndexForTreeNode(node);

            if (index >= 0 && index < getModel().getRowCount()) {
                int row = convertRowIndexToView(index);

                if (row != -1) {
                    addRowSelectionInterval(row, row);
                }
            }
        }
        getSelectionModel().setValueIsAdjusting(false);
    }

    private static DefaultMutableTreeNode findChildNode(DefaultMutableTreeNode parent, Task task) {
        Enumeration<TreeNode> children = parent.children();

        while (children.hasMoreElements()) {
            DefaultMutableTreeNode child = (DefaultMutableTreeNode) children.nextElement();

            if (child.getUserObject() == task) {
                return child;
            }
        }
        return null;
    }

    public void setSelectedTask(Task task) {
        DefaultMutableTreeNode node = findTaskNode(rootNode, task.id);

        // finished tasks and the root aren't displayed
        if (node != null && node != rootNode && treeTableModel.isVisible(node)) {
            int index = treeTableModel.getModelIndexForTreeNode(node);

            index = convertRowIndexToView(index);

            setRowSelectionInterval(index, index);

            Rectangle cellRect = getCellRect(index, 0, true);
            cellRect.height += getParent().getHeight() / 2;

            scrollRectToVisible(cellRect);
        }
    }

    @Override
    public void configComplete() {
        treeTableModel.expandTree();
    }

    @Override
    public void removeAllTasks() {
        rootNode.removeAllChildren();
        treeTableModel.refreshTree();
        tasksToMove.clear();
    }

    private DefaultMutableTreeNode findTaskNode(DefaultMutableTreeNode currentParent, int parentID) {
        if (parentID == taskID) {
            return rootNode;
        }
        Enumeration<TreeNode> children = currentParent.children();

        while (children.hasMoreElements()) {
            DefaultMutableTreeNode node = (DefaultMutableTreeNode) children.nextElement();

            Task task = (Task) node.getUserObject();

            if (task.id == parentID) {
                return node;
            }

            if (node.getChildCount() != 0) {
                DefaultMutableTreeNode result = findTaskNode(node, parentID);

                if (result != null) {
                    return result;
                }
            }
        }

        return null;
    }

    // the rows can change while dragging, remember the tasks instead
    private final List<Task> tasksToMove = new ArrayList<>();

    class TaskTransferHandler extends TransferHandler {

        @Override
        public int getSourceActions(JComponent c) {
            return MOVE;
        }

        @Override
        protected Transferable createTransferable(JComponent c) {
            tasksToMove.clear();

            for (int row : getSelectedRows()) {
                Task task = (Task) ((DefaultMutableTreeNode) treeTableModel.getNodeAtTableRow(row)).getUserObject();

                if (!task.serverControlled && !task.locked) {
                    tasksToMove.add(task);
                }
            }

            if (tasksToMove.isEmpty()) {
                return null;
            }
            return new StringSelection("");
        }

        @Override
        public boolean canImport(TransferSupport support) {
            return true;
        }

        @Override
        public boolean importData(TransferSupport support) {
            if (!mainFrame.isConnected()) {
                return false;
            }

            JTable.DropLocation dl = (JTable.DropLocation) support.getDropLocation();
            DefaultMutableTreeNode dropNode = (DefaultMutableTreeNode) treeTableModel.getNodeAtTableRow(dl.getRow());

            int parentID;
            int index;
            List<Task> tasks = new ArrayList<>(tasksToMove);

            if (dropNode == null) {
                // dropping after the last node on the tree, the server will correct the index
                parentID = taskID;
                index = Integer.MAX_VALUE;
            }
            else {
                Task dropTask = (Task) dropNode.getUserObject();

                // the drop row is always the row below where the insert line is
                parentID = dl.isInsertRow() ? dropTask.parentID : dropTask.id;
                index = dl.isInsertRow() ? dropTask.indexInParent : 0;

                // each task is inserted before the previous one, move them in reverse to keep them in the same order
                Collections.reverse(tasks);
            }

            // can't move a task into itself
            for (Task parent = mainFrame.getTaskModel().getTask(parentID); parent != null; parent = parent.parent) {
                if (tasks.contains(parent)) {
                    return false;
                }
            }

            mainFrame.getConnection().sendPacket(Basic.BulkUpdateStart());

            for (Task task : tasks) {
                UpdateTask update = new UpdateTask(RequestID.nextRequestID(), task);
                update.parentID = parentID;
                update.indexInParent = index;
                mainFrame.getConnection().sendPacket(update);
            }

            mainFrame.getConnection().sendPacket(Basic.BulkUpdateFinish());

            return true;
        }
    }
}
