package tree;

import data.Task;
import data.TimeData;
import net.byteseek.swing.treetable.TreeTableModel;
import packets.DailyReportMessage.DailyReport;
import packets.TaskInfo;
import packets.WeeklyReport;
import tree.ReportNode.CategoryNode;
import tree.ReportNode.TaskNode;
import tree.ReportNode.TotalNode;

import javax.swing.tree.DefaultMutableTreeNode;
import javax.swing.tree.TreeNode;
import java.time.Instant;
import java.time.LocalDate;
import java.time.ZoneId;
import java.util.ArrayList;
import java.util.Enumeration;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

import static taskglacier.MainFrame.mainFrame;

/**
 * Builds the tree for the daily and weekly reports.
 * <p>
 * The entire tree is built again for each report. Tasks can be moved, sessions can be changed or removed and the report for
 * today moves on to the next day. It's not worth trying to figure out which of the existing nodes are still correct.
 * Expanded rows stay expanded.
 */
public class ReportBuilder {
    private final DefaultMutableTreeNode rootNode;
    private final TreeTableModel treeTableModel;

    public ReportBuilder(DefaultMutableTreeNode rootNode, TreeTableModel treeTableModel) {
        this.rootNode = rootNode;
        this.treeTableModel = treeTableModel;
    }

    public void updateForDailyReport(DailyReport report) {
        update(List.of(report));
    }

    public void updateForWeeklyReport(WeeklyReport report) {
        String[] dates = new String[7];
        for (int i = 0; i < 7; i++) {
            DailyReport dailyReport = report.reports[i];

            dates[i] = String.format("%d/%d/%d", dailyReport.month, dailyReport.day, dailyReport.year);
        }

        if (treeTableModel instanceof WeeklyReportTreeTableModel model) {
            model.updateDateColumns(dates);
        }

        update(List.of(report.reports));
    }

    private void update(List<DailyReport> reports) {
        Set<List<Object>> expanded = new HashSet<>();
        findExpanded(rootNode, List.of(), expanded);

        build(reports);

        treeTableModel.expandNode(rootNode);
        treeTableModel.refreshTree();

        restoreExpanded(rootNode, List.of(), expanded);
    }

    private void build(List<DailyReport> reports) {
        int days = reports.size();

        Map<TimeData.TimeEntry, CategoryNode> categories = new HashMap<>();
        Map<TimeData.TimeCategory, TotalNode> totals = new HashMap<>();

        rootNode.removeAllChildren();
        rootNode.setAllowsChildren(true);

        for (int day = 0; day < days; day++) {
            DailyReport report = reports.get(day);

            for (DailyReport.TimePair pair : report.times) {
                Task task = mainFrame.getTaskModel().getTask(pair.taskID);

                if (task == null || pair.index >= task.sessions.size()) {
                    continue;
                }

                TaskInfo.Session session = task.sessions.get(pair.index);
                long millis = millisOnDay(session, report);

                for (TimeData.TimeEntry timeEntry : session.timeEntry) {
                    CategoryNode category = categories.get(timeEntry);

                    if (category == null) {
                        category = new CategoryNode(days, timeEntry);
                        categories.put(timeEntry, category);
                        rootNode.add(category);
                    }

                    TotalNode total = totals.get(timeEntry.category);

                    if (total == null) {
                        total = new TotalNode(days, timeEntry.category);
                        totals.put(timeEntry.category, total);
                        rootNode.add(total);
                    }

                    category.addMillis(day, millis);
                    total.addMillis(day, millis);
                    findOrCreateTaskNode(category, task, days).addMillis(day, millis);
                }
            }
        }

        for (CategoryNode category : categories.values()) {
            category.addChildrenMillis();
        }
    }

    // sessions can start before or stop after the day of the report. the server only counts the part that is on the day
    static long millisOnDay(TaskInfo.Session session, DailyReport report) {
        LocalDate date = report.getDate();
        Instant dayStart = date.atStartOfDay(ZoneId.systemDefault()).toInstant();
        Instant dayStop = date.plusDays(1).atStartOfDay(ZoneId.systemDefault()).toInstant();

        Instant start = session.startTime.isBefore(dayStart) ? dayStart : session.startTime;
        Instant stop = session.stopTime.orElse(report.time);
        stop = stop.isAfter(dayStop) ? dayStop : stop;

        return Math.max(0, stop.toEpochMilli() - start.toEpochMilli());
    }

    private TaskNode findOrCreateTaskNode(CategoryNode category, Task task, int days) {
        // start with the highest parent
        List<Task> path = new ArrayList<>();

        for (Task current = task; current != null; current = current.parent) {
            path.add(0, current);
        }

        DefaultMutableTreeNode node = category;

        for (Task pathTask : path) {
            TaskNode next = null;
            Enumeration<TreeNode> children = node.children();

            while (children.hasMoreElements() && next == null) {
                TaskNode child = (TaskNode) children.nextElement();

                if (child.task == pathTask) {
                    next = child;
                }
            }

            if (next == null) {
                next = new TaskNode(days, pathTask);
                node.add(next);
            }
            node = next;
        }
        return (TaskNode) node;
    }

    private static List<Object> childPath(List<Object> path, TreeNode child) {
        List<Object> childPath = new ArrayList<>(path);
        childPath.add(((ReportNode) child).key());
        return childPath;
    }

    private void findExpanded(TreeNode node, List<Object> path, Set<List<Object>> expanded) {
        Enumeration<? extends TreeNode> children = node.children();

        while (children.hasMoreElements()) {
            TreeNode child = children.nextElement();
            List<Object> childPath = childPath(path, child);

            if (child.getChildCount() != 0 && treeTableModel.isExpanded(child)) {
                expanded.add(childPath);
            }
            findExpanded(child, childPath, expanded);
        }
    }

    private void restoreExpanded(TreeNode node, List<Object> path, Set<List<Object>> expanded) {
        Enumeration<? extends TreeNode> children = node.children();

        while (children.hasMoreElements()) {
            TreeNode child = children.nextElement();
            List<Object> childPath = childPath(path, child);

            if (expanded.contains(childPath)) {
                treeTableModel.expandNode(child);
            }
            restoreExpanded(child, childPath, expanded);
        }
    }
}
