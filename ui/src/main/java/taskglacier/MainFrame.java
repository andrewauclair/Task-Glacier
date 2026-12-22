package taskglacier;

import com.formdev.flatlaf.FlatDarkLaf;
import com.formdev.flatlaf.FlatLaf;
import com.formdev.flatlaf.FlatLightLaf;
import data.ServerConnection;
import data.TaskModel;
import data.TimeData;
import dialogs.ConnectToServer;
import dialogs.RequestDailyReportDialog;
import dialogs.RequestWeeklyReportDialog;
import dialogs.UnspecifiedTask;
import io.github.andrewauclair.moderndocking.Dockable;
import io.github.andrewauclair.moderndocking.DockingRegion;
import io.github.andrewauclair.moderndocking.app.AppState;
import io.github.andrewauclair.moderndocking.app.Docking;
import io.github.andrewauclair.moderndocking.app.RootDockingPanel;
import io.github.andrewauclair.moderndocking.app.WindowLayoutBuilder;
import io.github.andrewauclair.moderndocking.event.DockingEvent;
import io.github.andrewauclair.moderndocking.exception.DockingLayoutException;
import io.github.andrewauclair.moderndocking.ext.ui.DockingUI;
import io.github.andrewauclair.moderndocking.internal.DockingListeners;
import io.github.andrewauclair.moderndocking.layouts.DockingLayouts;
import packets.Basic;
import packets.BugzillaInfo;
import packets.DailyReportMessage;
import packets.PacketType;
import packets.RequestDailyReport;
import packets.RequestID;
import packets.RequestWeeklyReport;
import packets.TaskStateChange;
import packets.WeeklyReport;
import panels.DailyReportPanel;
import panels.StatusBar;
import panels.TasksList;
import panels.WeeklyReportPanel;
import tray.SystemTrayDisplay;
import util.FailOnThreadViolationRepaintManager;

import javax.swing.*;
import java.awt.*;
import java.io.File;
import java.io.IOException;
import java.io.PrintWriter;
import java.io.StringWriter;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.time.DayOfWeek;
import java.time.LocalDate;
import java.util.HashMap;
import java.util.Map;
import java.util.Objects;
import java.util.prefs.Preferences;

import static java.time.temporal.TemporalAdjusters.previousOrSame;

public class MainFrame extends JFrame {
    public static Map<String, BugzillaInfo> bugzillaInfo = new HashMap<>();
    public static MainFrame mainFrame = null;
    ImageIcon appIcon16 = new ImageIcon(Objects.requireNonNull(System.getenv("TASK_GLACIER_DEV_INSTANCE") != null ? getClass().getResource("/work-in-progress (1).png") : getClass().getResource("/app-icon-16.png")));
    TrayIcon trayIcon = new TrayIcon(appIcon16.getImage(), "");
    TimeData timeData = new TimeData();
    // never null, sending packets while disconnected displays an error
    private ServerConnection connection = new ServerConnection();
    private boolean connected = false;
    private boolean unspecifiedTaskActive = false;
    private final StatusBar statusBar = new StatusBar();
    private TaskModel taskModel = new TaskModel();
    private SystemTrayDisplay systemTrayDisplay = new SystemTrayDisplay(this, trayIcon);

    private DailyReportPanel dailyReportToday;
    private WeeklyReportPanel weeklyReportCurrent;

    public MainFrame() throws IOException {
        mainFrame = this;

        Thread.setDefaultUncaughtExceptionHandler((t, e) -> {
            e.printStackTrace();

            StringWriter sw = new StringWriter();
            PrintWriter pw = new PrintWriter(sw);
            e.printStackTrace(pw);
            JOptionPane.showMessageDialog(MainFrame.this, sw.toString());
        });

        setLayout(new GridBagLayout());

        GridBagConstraints gbc = new GridBagConstraints();
        gbc.gridx = 0;
        gbc.gridy = 0;
        gbc.weightx = 1;
        gbc.weighty = 1;
        gbc.fill = GridBagConstraints.BOTH;

        RootDockingPanel root = new RootDockingPanel();
        add(root, gbc);

        setTitle("Task Glacier (Not Connected)");

        taskModel.addListener(statusBar);

        gbc.gridy++;
        gbc.weighty = 0;
        gbc.fill = GridBagConstraints.HORIZONTAL;

        add(statusBar, gbc);
        ImageIcon appIcon64 = new ImageIcon(Objects.requireNonNull(System.getenv("TASK_GLACIER_DEV_INSTANCE") != null ? getClass().getResource("/work-in-progress.png") : getClass().getResource("/app-icon-64.png")));

        setIconImage(appIcon64.getImage());
        if (SystemTray.isSupported()) {
            SystemTray tray = SystemTray.getSystemTray();

            try {
                tray.add(trayIcon);
            }
            catch (IllegalArgumentException | AWTException e) {
//                throw new RuntimeException(e);
            }
        }

        setSize(600, 400);
        Docking.initialize(this);

//        Settings.setDefaultTabPreference(DockableTabPreference.TOP_ALWAYS);

        DockingUI.initialize();
        Docking.registerDockingPanel(root, this);

//        Docking.addDockingListener(new DockingListener() {
//            @Override
//            public void dockingChange(DockingEvent dockingEvent) {
//                if ((dockingEvent.getDockable() instanceof DailyReportPanel || dockingEvent.getDockable() instanceof WeeklyReportPanel) &&
//                    dockingEvent.getID() == DockingEvent.ID.UNDOCKED &&
//                    !Floating.isFloating()) {
//                    SwingUtilities.invokeLater(() -> Docking.deregisterDockable(dockingEvent.getDockable()));
//                }
//            }
//        });
        new TasksList(this);
        dailyReportToday = new DailyReportPanel(this);
        weeklyReportCurrent = new WeeklyReportPanel(this);
        
        setDefaultCloseOperation(JFrame.HIDE_ON_CLOSE);

        WindowLayoutBuilder builder = new WindowLayoutBuilder("tasks");
        builder.dock("daily-report-today", "tasks", DockingRegion.SOUTH);
        builder.dock("weekly-report-current", "daily-report-today", DockingRegion.CENTER);

        AppState.setDefaultApplicationLayout(builder.buildApplicationLayout());
        DockingLayouts.addLayout("default", builder.buildApplicationLayout());

        setJMenuBar(new MenuBar(this));

        // now that the main frame is set up with the defaults, we can restore the layout
        File layoutFile;
        Preferences preferences;

        if (System.getenv("TASK_GLACIER_DEV_INSTANCE") != null) {
            preferences = Preferences.userNodeForPackage(ConnectToServer.class);
            layoutFile = new File(System.getenv("LOCALAPPDATA") + "/TaskGlacier/dev-layout.xml");
        }
        else {
            preferences = Preferences.userNodeForPackage(MainFrame.class);
            layoutFile = new File(System.getenv("LOCALAPPDATA") + "/TaskGlacier/layout.xml");
        }

        AppState.setPersistFile(layoutFile);

        if (preferences.get("IP-Address", null) != null) {
            try {
                createConnection(preferences.get("IP-Address", null), preferences.getInt("Port", 0));
            }
            catch (Exception e) {
                e.printStackTrace();
            }
        }
        statusBar.setConnected(isConnected());

        // refresh current daily and weekly reports every 5 minutes
        Timer timer = new Timer(5 * 60 * 1000, e1 -> {
            if (!isConnected()) {
                return;
            }

            for (Dockable dockable : Docking.getDockables()) {
                if (!Docking.isDocked(dockable)) {
                    continue;
                }
                if (dockable instanceof DailyReportPanel dailyReport) {
                    if (dailyReport.isToday()) {
                        RequestDailyReport request = new RequestDailyReport(RequestID.nextRequestID());
                        request.month = dailyReport.getMonth();
                        request.day = dailyReport.getDay();
                        request.year = dailyReport.getYear();

                        mainFrame.getConnection().sendPacket(request);
                    }
                }
                else if (dockable instanceof WeeklyReportPanel weeklyReport) {
                    if (weeklyReport.isCurrentWeek()) {
                        RequestWeeklyReport request = new RequestWeeklyReport(RequestID.nextRequestID());
                        request.month = weeklyReport.getMonth();
                        request.day = weeklyReport.getDay();
                        request.year = weeklyReport.getYear();

                        mainFrame.getConnection().sendPacket(request);
                    }
                }
            }
        });
        timer.setRepeats(true);

        timer.start();

        DockingListeners.addDockingListener(dockingEvent -> {
            if (!dockingEvent.isTemporary() && dockingEvent.getID() == DockingEvent.ID.UNDOCKED && dockingEvent.getDockable() instanceof DailyReportPanel) {
                // unregister the daily report panel
//                SwingUtilities.invokeLater(() -> Docking.deregisterDockable(dockingEvent.getDockable()));
            }
        });
        // if we're connected, we'll wait for the request config to complete before restoring
        restoreLayout();
    }

    public static void restoreLayout() {
        try {
            AppState.restore();
        }
        catch (DockingLayoutException e) {
            // something happened trying to load the layout file, record it here
            e.printStackTrace();
        }

        AppState.setAutoPersist(true);
    }

    public static void main(String[] args) {
        SwingUtilities.invokeLater(() -> {
            configureLookAndFeel();
            try {
                new MainFrame();
                mainFrame.setVisible(true);
            }
            catch (IOException e) {
                throw new RuntimeException(e);
            }
        });
    }

    private static void configureLookAndFeel() {
        try {
            FlatLaf.registerCustomDefaultsSource("docking");

            String lookAndFeel = "dark";
            switch (lookAndFeel) {
                case "light":
                    UIManager.setLookAndFeel(new FlatLightLaf());
                    break;
                case "dark":
                    UIManager.setLookAndFeel(new FlatDarkLaf());
                    break;
                default:
                    try {
                        UIManager.setLookAndFeel(UIManager.getSystemLookAndFeelClassName());
                    }
                    catch (ClassNotFoundException | InstantiationException | IllegalAccessException |
                           UnsupportedLookAndFeelException ex) {
                        throw new RuntimeException(ex);
                    }
                    break;
            }
            FlatLaf.updateUI();
        }
        catch (Exception e) {
            e.printStackTrace();
            try {
                UIManager.setLookAndFeel(UIManager.getSystemLookAndFeelClassName());
            }
            catch (ClassNotFoundException | InstantiationException | IllegalAccessException |
                   UnsupportedLookAndFeelException ex) {
                throw new RuntimeException(ex);
            }
        }
        UIManager.getDefaults().put("TabbedPane.contentBorderInsets", new Insets(0, 0, 0, 0));
        UIManager.getDefaults().put("TabbedPane.tabsOverlapBorder", true);

//        FailOnThreadViolationRepaintManager.install();
    }

    public boolean isConnected() {
        return connected;
    }

    public ServerConnection getConnection() {
        return connection;
    }

    public TaskModel getTaskModel() {
        return taskModel;
    }

    public void disconnect() {
        if (!connected) {
            return;
        }
        connected = false;

        connection.close();
        connection = new ServerConnection();

        unspecifiedTaskActive = false;

        if (UnspecifiedTask.openInstance != null) {
            UnspecifiedTask.openInstance.dispose();
        }

        setTitle("Task Glacier (Not Connected)");
        setCursor(Cursor.getDefaultCursor());

        ((MenuBar) getJMenuBar()).disconnected();
        statusBar.setConnected(false);

        bugzillaInfo.clear();
        taskModel.clear();
    }

    /**
     * The connection was closed by something other than the user. Make sure they know about it, no time is being recorded.
     */
    public void connectionLost(ServerConnection lost, String reason) {
        if (!connected || lost != connection) {
            return;
        }

        disconnect();

        String message = "Lost the connection to the server. Changes can't be saved until it is connected again.";

        // the main frame is usually hidden in the system tray
        if (!isVisible()) {
            trayIcon.displayMessage("Task Glacier", message, TrayIcon.MessageType.ERROR);
        }
        // don't block the caller, it could be in the middle of sending something
        SwingUtilities.invokeLater(() -> JOptionPane.showMessageDialog(this, message + (reason == null ? "" : "\n\n" + reason), "Connection Lost", JOptionPane.ERROR_MESSAGE));
    }

    public void createConnection(String ipAddress, int port) throws IOException {
        disconnect();

        Socket socket = new Socket();

        try {
            socket.connect(new InetSocketAddress(ipAddress, port), 500);
            socket.setTcpNoDelay(true);

            connection = new ServerConnection(socket);
        }
        catch (IOException | IllegalArgumentException e) {
            socket.close();
            throw e;
        }
        connected = true;

        setTitle("Task Glacier (Connected - " + ipAddress + ":" + port + ")");

        ServerConnection current = connection;

        Thread listen = new Thread(() -> {
            String reason = null;

            try {
                current.run(this);
            }
            catch (IOException e) {
                reason = e.getMessage();
            }
            finally {
                String finalReason = reason;
                SwingUtilities.invokeLater(() -> connectionLost(current, finalReason));
            }
        }, "Server Connection");
        listen.setDaemon(true);
        listen.start();

        ((MenuBar) getJMenuBar()).connected();
        statusBar.setConnected(true);

        connection.sendPacket(Basic.VersionRequest());
        connection.sendPacket(Basic.RequestConfig());
    }

    public void receivedDailyReport(DailyReportMessage dailyReport) {
        boolean userRequested = dailyReport.getRequestID() == RequestDailyReportDialog.requestID;

        if (userRequested) {
            RequestDailyReportDialog.requestID = 0;
        }

        if (!dailyReport.isReportFound() && userRequested) {
            String name = String.format("%d/%d/%d", dailyReport.getReport().month, dailyReport.getReport().day, dailyReport.getReport().year);
            JOptionPane.showMessageDialog(MainFrame.this, String.format("Daily Report for %s not found", name));
            return;
        }

        LocalDate now = LocalDate.now();

        int month = now.getMonthValue();
        int day = now.getDayOfMonth();
        int year = now.getYear();

        DailyReportPanel panel = null;

        String persistentID = String.format("daily-report-%d-%d-%d", dailyReport.getReport().month, dailyReport.getReport().day, dailyReport.getReport().year);
        boolean isToday = dailyReport.getReport().month == month && dailyReport.getReport().day == day && dailyReport.getReport().year == year;

        if (isToday) {
            panel = dailyReportToday;
        }
        else if (Docking.isDockableRegistered(persistentID)) {
            for (Dockable dockable : Docking.getDockables()) {
                if (dockable.getPersistentID().equals(persistentID)) {
                    panel = (DailyReportPanel) dockable;
                    break;
                }
            }
            if (panel == null) {
                return;
            }
        }
        else {
            panel = new DailyReportPanel(this, dailyReport.getReport().getDate());
        }
        panel.update(dailyReport);

        // the system tray only displays today, ignore the other reports that are open
        if (isToday) {
            systemTrayDisplay.dailyReportPanel.update(dailyReport);
        }

        if (userRequested) {
            Docking.display(panel);
        }
    }

    public void receivedWeeklyReport(WeeklyReport weeklyReport) {
        boolean userRequested = weeklyReport.getRequestID() == RequestWeeklyReportDialog.requestID;

        if (userRequested) {
            RequestWeeklyReportDialog.requestID = 0;
        }

        WeeklyReportPanel panel = null;

        DailyReportMessage.DailyReport dailyReport = weeklyReport.reports[0];

        LocalDate now = LocalDate.now();

        LocalDate sunday = now.with(previousOrSame(DayOfWeek.SUNDAY));

        int month = sunday.getMonthValue();
        int day = sunday.getDayOfMonth();
        int year = sunday.getYear();

        String persistentID = String.format("weekly-report-%d-%d-%d", dailyReport.month, dailyReport.day, dailyReport.year);
        boolean isCurrentWeek = dailyReport.month == month && dailyReport.day == day && dailyReport.year == year;

        if (isCurrentWeek) {
            panel = weeklyReportCurrent;
        }
        else if (Docking.isDockableRegistered(persistentID)) {
            for (Dockable dockable : Docking.getDockables()) {
                if (dockable.getPersistentID().equals(persistentID)) {
                    panel = (WeeklyReportPanel) dockable;
                    break;
                }
            }
            if (panel == null) {
                return;
            }
        }
        else {
            panel = new WeeklyReportPanel(this, dailyReport.getDate());
        }
        panel.update(weeklyReport);

        if (userRequested) {
            Docking.display(panel);
        }
    }

    public TimeData getTimeData() {
        return timeData;
    }

    public void startUnspecifiedTask() {
        // it can't be started again. the dialog must have been closed without picking a task, open it again
        if (unspecifiedTaskActive) {
            unspecifiedTaskActive();
            return;
        }

        TaskStateChange startUnspecified = new TaskStateChange(RequestID.nextRequestID());

        startUnspecified.packetType = PacketType.START_UNSPECIFIED_TASK;

        getConnection().sendPacket(startUnspecified);
    }

    public void unspecifiedTaskActive() {
        unspecifiedTaskActive = true;

        mainFrame.setVisible(true);

        if (UnspecifiedTask.openInstance != null) {
            UnspecifiedTask.openInstance.toFront();
            return;
        }

        // the dialog blocks until it's closed, let the packet that got us here finish first
        SwingUtilities.invokeLater(() -> {
            if (unspecifiedTaskActive && UnspecifiedTask.openInstance == null) {
                new UnspecifiedTask(this).setVisible(true);
            }
        });
    }

    public void unspecifiedTaskStopped() {
        unspecifiedTaskActive = false;

        if (UnspecifiedTask.openInstance != null) {
            UnspecifiedTask.openInstance.dispose();
        }
    }

    public SystemTrayDisplay getSystemTrayDisplay() {
        return systemTrayDisplay;
    }
}
