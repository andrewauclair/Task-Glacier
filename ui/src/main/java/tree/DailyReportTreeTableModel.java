package tree;

import net.byteseek.swing.treetable.TableUtils;
import net.byteseek.swing.treetable.TreeTableModel;

import javax.swing.table.DefaultTableColumnModel;
import javax.swing.table.TableColumnModel;
import javax.swing.tree.TreeNode;

public class DailyReportTreeTableModel extends TreeTableModel {
    public DailyReportTreeTableModel(TreeNode rootNode) {
        super(rootNode, false);

        setGroupingComparator(ReportNode.COMPARATOR);
    }

    public int getFirstTotalsRowIndex() {
        return ReportNode.firstTotalsRow(rootNode, this, getTable());
    }

    @Override
    public Class<?> getColumnClass(final int columnIndex) {
        if (columnIndex == 1) {
            return long.class;
        }
        return String.class;
    }

    @Override
    public Object getColumnValue(final TreeNode node, final int column) {
        if (node instanceof ReportNode reportNode) {
            return column == 0 ? reportNode.description() : reportNode.minutes(0);
        }
        return null;
    }

    @Override
    protected TableColumnModel createTableColumnModel() {
        TableColumnModel result = new DefaultTableColumnModel();
        result.addColumn(TableUtils.createColumn(0, "Description"));
        result.addColumn(TableUtils.createColumn(1, "Time"));
        return result;
    }
}
