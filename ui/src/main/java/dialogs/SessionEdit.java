package dialogs;

import packets.PacketType;
import packets.RequestID;
import packets.TaskInfo;
import packets.UpdateTaskTimes;
import raven.datetime.DatePicker;
import raven.datetime.TimePicker;
import taskglacier.MainFrame;
import util.LabeledComponent;

import javax.swing.*;
import java.awt.*;
import java.time.Instant;
import java.time.ZoneId;
import java.time.ZonedDateTime;
import java.time.temporal.ChronoUnit;
import java.util.Collections;
import java.util.Optional;

public class SessionEdit extends JDialog {
    public static SessionEdit openInstance = null;
    public static int requestID = 0;

    public TaskInfo.Session session = null;

    private DatePicker startDatePicker = new DatePicker();
    private DatePicker stopDatePicker = new DatePicker();

    private TimePicker startTimePicker = new TimePicker();
    private TimePicker stopTimePicker = new TimePicker();

    JFormattedTextField startDate = new JFormattedTextField();
    JFormattedTextField stopDate = new JFormattedTextField();

    JFormattedTextField startTime = new JFormattedTextField();
    JFormattedTextField stopTime = new JFormattedTextField();

    JCheckBox stopPresent = new JCheckBox("Include Stop");

    JButton ok = new JButton("OK");
    JButton cancel = new JButton("Cancel");
    JButton apply = new JButton("Apply");

    boolean newSession = true;
    int sessionIndex = 0;

    // the session before it was edited
    private TaskInfo.Session original = null;
    // the session we're waiting on the server to check for overlaps
    private TaskInfo.Session pending = null;
    private boolean closeOnSuccess = false;

    public SessionEdit(MainFrame mainFrame, int taskID) {
        super(mainFrame);

        setModalityType(ModalityType.APPLICATION_MODAL);
        setDefaultCloseOperation(WindowConstants.DISPOSE_ON_CLOSE);

        setTitle("Add Session");

        startDatePicker.setDateFormat("MM/dd/yyyy");
        stopDatePicker.setDateFormat("MM/dd/yyyy");

        startDate.setText("--/--/----");
        stopDate.setText("--/--/----");

        startDatePicker.setEditor(startDate);
        stopDatePicker.setEditor(stopDate);

        startTime.setText("--:--:-- --");
        stopTime.setText("--:--:-- --");

        startTimePicker.setEditor(startTime);
        stopTimePicker.setEditor(stopTime);

        JPanel start = new JPanel();
        start.setBorder(BorderFactory.createTitledBorder("Start"));

        start.add(new LabeledComponent("Date", startDate));
        start.add(new LabeledComponent("Time", startTime));

        JPanel stop = new JPanel();
        stop.setBorder(BorderFactory.createTitledBorder("Stop"));

        stop.add(new LabeledComponent("Date", stopDate));
        stop.add(new LabeledComponent("Time", stopTime));

        setLayout(new GridBagLayout());

        GridBagConstraints gbc = new GridBagConstraints();
        gbc.anchor = GridBagConstraints.NORTHWEST;
        gbc.insets = new Insets(5, 5, 5, 5);
        gbc.gridx = 0;
        gbc.gridy = 0;
        gbc.weightx = 0;
        gbc.weighty = 0;

        gbc.gridx++;

        add(stopPresent, gbc);
        gbc.gridx = 0;
        gbc.gridy++;

        gbc.weightx = 1;
        gbc.weighty = 1;
        gbc.fill = GridBagConstraints.HORIZONTAL;

        add(createStartPanel(), gbc);
        gbc.gridx++;

        add(createStopPanel(), gbc);
        gbc.gridy++;

        // Wait for the response before closing. If there is an overlap the dialog stays open so that it can be fixed.
        ok.addActionListener(e -> checkSession(mainFrame, taskID, true));

        cancel.addActionListener(e -> dispose());

        apply.setEnabled(false);

        apply.addActionListener(e -> checkSession(mainFrame, taskID, false));

        ok.setEnabled(false);

        startDate.addPropertyChangeListener(e -> updateApply());
        startTime.addPropertyChangeListener(e -> updateApply());
        stopPresent.addActionListener(e -> updateApply());
        stopDate.addPropertyChangeListener(e -> updateApply());
        stopTime.addPropertyChangeListener(e -> updateApply());

        gbc.weightx = 0;
        gbc.weighty = 0;

        gbc.anchor = GridBagConstraints.SOUTHEAST;
        gbc.fill = GridBagConstraints.NONE;
        gbc.gridx = 0;
        gbc.gridwidth = 2;

        add(createButtonPanel(), gbc);

        setSize(400, 200);

        // center on the main frame
        setLocationRelativeTo(mainFrame);

        stopPresent.addActionListener(e -> {
            stopDate.setEnabled(stopPresent.isSelected());
            stopTime.setEnabled(stopPresent.isSelected());
        });

        // a new session must have a stop time, starting the task is how to create a session without one
        stopPresent.setSelected(true);
        stopPresent.setEnabled(false);
    }

    // edit a session that exists on the server
    public SessionEdit(MainFrame mainFrame, int taskID, TaskInfo.Session session, int sessionIndex) {
        this(mainFrame, taskID, session);

        this.sessionIndex = sessionIndex;
        newSession = false;
    }

    // edit a session that has not been added on the server yet
    public SessionEdit(MainFrame mainFrame, int taskID, TaskInfo.Session session) {
        this(mainFrame, taskID);

        setTitle("Edit Session");

        this.session = session;
        this.original = session;

        ZonedDateTime startDateTime = session.startTime.atZone(ZoneId.systemDefault());
        startDatePicker.setSelectedDate(startDateTime.toLocalDate());
        startTimePicker.setSelectedTime(startDateTime.toLocalTime());

        stopPresent.setSelected(session.stopTime.isPresent());
        stopDate.setEnabled(session.stopTime.isPresent());
        stopTime.setEnabled(session.stopTime.isPresent());

        if (session.stopTime.isPresent()) {
            ZonedDateTime stopDateTime = session.stopTime.get().atZone(ZoneId.systemDefault());
            stopDatePicker.setSelectedDate(stopDateTime.toLocalDate());
            stopTimePicker.setSelectedTime(stopDateTime.toLocalTime());
        }

        updateApply();
    }

    // The time picker doesn't have seconds. If the time wasn't changed then keep the original time, otherwise the seconds
    // would be removed and the session could end up overlapping with the session before it.
    private static Instant selectedTime(DatePicker date, TimePicker time, Optional<Instant> original) {
        ZonedDateTime selected = ZonedDateTime.of(date.getSelectedDate(), time.getSelectedTime(), ZoneId.systemDefault());

        if (original.isPresent() && original.get().atZone(ZoneId.systemDefault()).truncatedTo(ChronoUnit.MINUTES).equals(selected.truncatedTo(ChronoUnit.MINUTES))) {
            return original.get();
        }
        return selected.toInstant();
    }

    private void checkSession(MainFrame mainFrame, int taskID, boolean close) {
        Instant startTime = selectedTime(startDatePicker, startTimePicker, Optional.ofNullable(original).map(session -> session.startTime));
        Optional<Instant> stopTime = Optional.empty();

        if (stopPresent.isSelected()) {
            stopTime = Optional.of(selectedTime(stopDatePicker, stopTimePicker, Optional.ofNullable(original).flatMap(session -> session.stopTime)));
        }

        // nothing changed since the last time it was checked
        if (session != null && session.startTime.equals(startTime) && session.stopTime.equals(stopTime)) {
            if (close) {
                dispose();
            }
            return;
        }

        RequestID requestID = RequestID.nextRequestID();

        UpdateTaskTimes packet = new UpdateTaskTimes(newSession ? PacketType.ADD_TASK_SESSION : PacketType.EDIT_TASK_SESSION, requestID, taskID, sessionIndex, startTime,
                stopTime);
        packet.checkForOverlap = true;

        if (mainFrame.getConnection().sendPacket(packet)) {
            SessionEdit.requestID = requestID.getId();
            openInstance = this;
            pending = new TaskInfo.Session(startTime, stopTime, Collections.emptyList());
            closeOnSuccess = close;

            ok.setEnabled(false);
            apply.setEnabled(false);
        }
    }

    public void failureResponse(String message) {
        requestID = 0;
        pending = null;

        updateApply();

        JOptionPane.showMessageDialog(this, message, "Failure", JOptionPane.ERROR_MESSAGE);
    }

    @Override
    public void dispose() {
        if (openInstance == this) {
            openInstance = null;
            requestID = 0;
        }
        super.dispose();
    }

    public void successResponse() {
        requestID = 0;
        session = pending;
        pending = null;

        if (closeOnSuccess) {
            dispose();
        }
        else {
            ok.setEnabled(true);
        }
    }

    private JPanel createStartPanel() {
        JPanel panel = new JPanel(new GridBagLayout());
        panel.setBorder(BorderFactory.createTitledBorder("Start"));

        GridBagConstraints gbc = new GridBagConstraints();
        gbc.anchor = GridBagConstraints.NORTHWEST;
        gbc.insets = new Insets(5, 5, 5, 5);
        gbc.gridx = 0;
        gbc.gridy = 0;
        gbc.fill = GridBagConstraints.HORIZONTAL;
        gbc.weightx = 1;
        gbc.weighty = 0;

        panel.add(new LabeledComponent("Date", startDate), gbc);
        gbc.gridy++;

        panel.add(new LabeledComponent("Time", startTime), gbc);
        gbc.gridy++;

        return panel;
    }

    private JPanel createStopPanel() {
        JPanel panel = new JPanel(new GridBagLayout());
        panel.setBorder(BorderFactory.createTitledBorder("Stop"));

        GridBagConstraints gbc = new GridBagConstraints();
        gbc.anchor = GridBagConstraints.NORTHWEST;
        gbc.insets = new Insets(5, 5, 5, 5);
        gbc.gridx = 0;
        gbc.gridy = 0;
        gbc.fill = GridBagConstraints.HORIZONTAL;
        gbc.weightx = 1;
        gbc.weighty = 0;

        panel.add(new LabeledComponent("Date", stopDate), gbc);
        gbc.gridy++;

        panel.add(new LabeledComponent("Time", stopTime), gbc);
        gbc.gridy++;

        return panel;
    }

    private JPanel createButtonPanel() {
        JPanel panel = new JPanel(new GridBagLayout());

        GridBagConstraints gbc = new GridBagConstraints();
        gbc.anchor = GridBagConstraints.NORTHWEST;
        gbc.insets = new Insets(5, 5, 5, 5);
        gbc.gridx = 0;
        gbc.gridy = 0;
        gbc.fill = GridBagConstraints.HORIZONTAL;
        gbc.weightx = 1;
        gbc.weighty = 0;

        panel.add(ok, gbc);
        gbc.gridx++;

        panel.add(cancel, gbc);
        gbc.gridx++;

        panel.add(apply, gbc);
        gbc.gridx++;

        return panel;
    }

    private void updateApply() {
        boolean startValid = startDatePicker.isDateSelected() && startTimePicker.isTimeSelected();
        boolean stopValid = !stopPresent.isSelected() || (stopDatePicker.isDateSelected() && stopTimePicker.isTimeSelected());

        // wait for the response to the last check
        boolean waiting = pending != null;

        ok.setEnabled(startValid && stopValid && !waiting);
        apply.setEnabled(startValid && stopValid && !waiting);
    }
}
