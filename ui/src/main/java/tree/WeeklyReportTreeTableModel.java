package tree;

import net.byteseek.swing.treetable.TableUtils;
import net.byteseek.swing.treetable.TreeTableModel;

import javax.swing.table.DefaultTableColumnModel;
import javax.swing.table.TableColumnModel;
import javax.swing.tree.TreeNode;

public class WeeklyReportTreeTableModel extends TreeTableModel {
    public WeeklyReportTreeTableModel(TreeNode rootNode) {
        super(rootNode, false);

        setGroupingComparator(ReportNode.COMPARATOR);
    }

    public int getFirstTotalsRowIndex() {
        return ReportNode.firstTotalsRow(rootNode, this, getTable());
    }

    @Override
    public Class<?> getColumnClass(final int columnIndex) {
        if (columnIndex >= 1 && columnIndex <= 8) {
            return long.class;
        }
        return String.class;
    }

    @Override
    public Object getColumnValue(final TreeNode node, final int column) {
        if (node instanceof ReportNode reportNode) {
            return switch (column) {
                case 0 -> reportNode.description();
                case 8 -> reportNode.totalMinutes();
                default -> reportNode.minutes(column - 1);
            };
        }
        return null;
    }

    @Override
    protected TableColumnModel createTableColumnModel() {
        TableColumnModel result = new DefaultTableColumnModel();
        result.addColumn(TableUtils.createColumn(0, "Description"));

        for (int i = 0; i < 7; i++) {
            result.addColumn(TableUtils.createColumn(i + 1, ""));
        }

        result.addColumn(TableUtils.createColumn(8, "Time"));

        return result;
    }

    public void updateDateColumns(String[] dates) {
        TableColumnModel result = getTableColumnModel();
        for (int i = 0; i < 7; i++) {
            result.getColumn(i + 1).setHeaderValue(dates[i]);
        }
    }
}
