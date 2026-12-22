package dialogs;

import config.Sessions;
import data.TimeData;

import javax.swing.*;
import java.awt.*;
import java.time.ZoneId;
import java.time.format.DateTimeFormatter;
import java.util.List;

/**
 * After changing a time code for a task, go through the sessions of the task and ask which ones should use the new code.
 */
public class UpdateSessionTimeCode extends JDialog {
    private static final DateTimeFormatter FORMATTER = DateTimeFormatter.ofPattern("MM/dd/yyyy hh:mm:ss a");

    private final JLabel sessionNumber = new JLabel();
    private final JLabel sessionStart = new JLabel();
    private final JLabel currentTimeCode = new JLabel();

    // sessions that don't already use the new code
    private final List<Sessions.SessionRow> sessions;
    private final TimeData.TimeCategory category;
    private int currentSession = 0;

    // does nothing if there aren't any sessions to change
    public static void display(Window parent, List<Sessions.SessionRow> sessions, TimeData.TimeCategory category, TimeData.TimeCode newCode) {
        List<Sessions.SessionRow> needsChange = sessions.stream()
                .filter(session -> !session.removed && !currentCode(session, category).equals(newCode))
                .toList();

        if (!needsChange.isEmpty()) {
            new UpdateSessionTimeCode(parent, needsChange, category, newCode).setVisible(true);
        }
    }

    private static TimeData.TimeCode currentCode(Sessions.SessionRow session, TimeData.TimeCategory category) {
        return session.timeEntry.stream()
                .filter(entry -> entry.category.equals(category))
                .map(entry -> entry.code)
                .findFirst()
                .orElseGet(TimeData.TimeCode::unknown);
    }

    private UpdateSessionTimeCode(Window parent, List<Sessions.SessionRow> sessions, TimeData.TimeCategory category, TimeData.TimeCode newCode) {
        super(parent);

        this.sessions = sessions;
        this.category = category;

        setTitle("Update Session Time Code");

        setModalityType(ModalityType.APPLICATION_MODAL);
        setDefaultCloseOperation(WindowConstants.DISPOSE_ON_CLOSE);

        JButton apply = new JButton("Apply");
        JButton applyAll = new JButton("Apply to All");
        JButton skip = new JButton("Skip");

        GridBagConstraints gbc = new GridBagConstraints();
        gbc.gridx = 0;
        gbc.gridy = 0;
        gbc.insets = new Insets(2, 10, 2, 10);

        setLayout(new GridBagLayout());

        for (JLabel label : List.of(new JLabel("Update Time Code for Time Category: " + category.name), sessionNumber, sessionStart, currentTimeCode, new JLabel("New Time Code: " + newCode.name))) {
            add(label, gbc);
            gbc.gridy++;
        }

        JPanel buttons = new JPanel(new FlowLayout());
        buttons.add(apply);
        buttons.add(applyAll);
        buttons.add(skip);

        add(buttons, gbc);

        apply.addActionListener(e -> {
            changeCode(sessions.get(currentSession), newCode);
            next();
        });
        applyAll.addActionListener(e -> {
            for (int i = currentSession; i < sessions.size(); i++) {
                changeCode(sessions.get(i), newCode);
            }
            dispose();
        });
        skip.addActionListener(e -> next());

        displaySession();

        pack();

        // center on the main frame
        setLocationRelativeTo(parent);
    }

    private void changeCode(Sessions.SessionRow session, TimeData.TimeCode newCode) {
        session.modified = true;
        // also remove unknown, it's only there for sessions that don't have any categories
        session.timeEntry.removeIf(entry -> entry.category.equals(category) || entry.category.id == 0);
        session.timeEntry.add(new TimeData.TimeEntry(category, newCode));
    }

    private void next() {
        currentSession++;

        if (currentSession < sessions.size()) {
            displaySession();
        }
        else {
            dispose();
        }
    }

    private void displaySession() {
        Sessions.SessionRow session = sessions.get(currentSession);

        sessionNumber.setText("Session " + (currentSession + 1) + " of " + sessions.size());
        sessionStart.setText("Start: " + session.getStart().atZone(ZoneId.systemDefault()).format(FORMATTER));
        currentTimeCode.setText("Current Time Code: " + currentCode(session, category).name);
    }
}
