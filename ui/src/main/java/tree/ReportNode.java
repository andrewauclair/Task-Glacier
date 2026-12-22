package tree;

import data.Task;
import data.TimeData;

import javax.swing.*;
import javax.swing.tree.DefaultMutableTreeNode;
import javax.swing.tree.TreeNode;
import java.util.Comparator;
import java.util.Enumeration;
import java.util.List;
import java.util.concurrent.TimeUnit;

/**
 * A row in the daily or weekly report. Has a time for each day of the report, 1 day for daily and 7 days for weekly.
 */
public abstract class ReportNode extends DefaultMutableTreeNode {
    // Totals are always last and in order of category. Categories are grouped together. Otherwise, sort by the most time.
    static final Comparator<TreeNode> COMPARATOR = (o1, o2) -> {
        ReportNode a = (ReportNode) o1;
        ReportNode b = (ReportNode) o2;

        if (a instanceof TotalNode || b instanceof TotalNode) {
            if (a instanceof TotalNode totalA && b instanceof TotalNode totalB) {
                return Integer.compare(totalA.category.id, totalB.category.id);
            }
            return a instanceof TotalNode ? 1 : -1;
        }

        if (a instanceof CategoryNode categoryA && b instanceof CategoryNode categoryB && categoryA.entry.category.id != categoryB.entry.category.id) {
            return Integer.compare(categoryA.entry.category.id, categoryB.entry.category.id);
        }

        return Long.compare(b.totalMillis(), a.totalMillis());
    };

    // milliseconds, only converted to minutes when displayed. rounding every session would lose time.
    // null for days that don't have any time
    private final Long[] millis;

    ReportNode(int days) {
        millis = new Long[days];
    }

    void addMillis(int day, long value) {
        millis[day] = millis[day] == null ? value : millis[day] + value;
    }

    // adds the time from all the tasks below this one
    void addChildrenMillis() {
        Enumeration<TreeNode> children = children();

        while (children.hasMoreElements()) {
            ReportNode child = (ReportNode) children.nextElement();
            child.addChildrenMillis();

            // categories already contain the time of every task in them
            if (this instanceof TaskNode) {
                for (int i = 0; i < millis.length; i++) {
                    if (child.millis[i] != null) {
                        addMillis(i, child.millis[i]);
                    }
                }
            }
        }
    }

    Long minutes(int day) {
        return millis[day] == null ? null : TimeUnit.MILLISECONDS.toMinutes(millis[day]);
    }

    long totalMillis() {
        long total = 0;

        for (Long day : millis) {
            total += day == null ? 0 : day;
        }
        return total;
    }

    Long totalMinutes() {
        return TimeUnit.MILLISECONDS.toMinutes(totalMillis());
    }

    abstract String description();

    // identifies the same row in the next version of the report
    abstract Object key();

    // row in the table of the first category total, or 0 if there aren't any
    static int firstTotalsRow(TreeNode rootNode, net.byteseek.swing.treetable.TreeTableModel model, JTable table) {
        int first = 0;

        Enumeration<? extends TreeNode> children = rootNode.children();

        while (children.hasMoreElements()) {
            TreeNode node = children.nextElement();

            if (node instanceof TotalNode) {
                int index = model.getModelIndexForTreeNode(node);

                if (index >= 0 && index < table.getRowCount()) {
                    int row = table.convertRowIndexToView(index);
                    first = first == 0 ? row : Math.min(first, row);
                }
            }
        }
        return first;
    }

    static class CategoryNode extends ReportNode {
        final TimeData.TimeEntry entry;

        CategoryNode(int days, TimeData.TimeEntry entry) {
            super(days);
            this.entry = entry;
        }

        @Override
        String description() {
            return entry.category.name + " - " + entry.code.name;
        }

        @Override
        Object key() {
            return List.of(entry.category.id, entry.code.id);
        }
    }

    static class TaskNode extends ReportNode {
        final Task task;

        TaskNode(int days, Task task) {
            super(days);
            this.task = task;
        }

        @Override
        String description() {
            return task.name;
        }

        @Override
        Object key() {
            return task.id;
        }
    }

    static class TotalNode extends ReportNode {
        final TimeData.TimeCategory category;

        TotalNode(int days, TimeData.TimeCategory category) {
            super(days);
            this.category = category;
        }

        @Override
        String description() {
            return category.name;
        }

        @Override
        Object key() {
            return "total " + category.id;
        }
    }
}
