/**
 * @licence app begin@
 * Copyright (C) 2011-2012  BMW AG
 *
 * This file is part of COVESA Project Dlt Viewer.
 *
 * Contributions are licensed to the COVESA Alliance under one or more
 * Contribution License Agreements.
 *
 * \copyright
 * This Source Code Form is subject to the terms of the
 * Mozilla Public License, v. 2.0. If a  copy of the MPL was not distributed with
 * this file, You can obtain one at http://mozilla.org/MPL/2.0/.
 *
 * \file mainwindow.h
 * For further information see http://www.covesa.global/.
 * @licence end@
 */

#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QFile>
#include <QAction>
#include <QList>
#include <QString>
#include <QTimer>
#include <QDir>
#include <QShortcut>
#include <QMessageBox>
#include <QColor>
#include <QComboBox>
#include <QProgressBar>
#include <QVector>
#include <QPointer>

#include <QTableWidget>
#include <QAbstractItemModel>
#include <QStandardItemModel>
#include <QHeaderView>


#include <QTableWidget>
#include <QAbstractItemModel>
#include <QStandardItemModel>

#include "tablemodel.h"
#include "settingsdialog.h"
#include "searchdialog.h"
#include "messagestore.h"
#include "indexservice.h"
#include "decodecacheservice.h"
#include "filterdialog.h"
#include "dltfileindexer.h"
#include "workingdirectory.h"
#include "exporterdialog.h"
#include "searchtablemodel.h"
#include "ui_mainwindow.h"
#include "searchform.h"
#include "updatechecker.h"
#include "crlffilterwindow.h"
#include "qdltimporter.h"

/**
 * @brief Namespace to contain the toolbar positions.
 * You should always remember to update these enums if you
 * add, remove or re-arrange actions in the toolbars!
 * If you add separators, please add "Separator" lines similar
 * to those below, to make it obvious why the numbering scheme is
 * leaping over some numbers.
 */
namespace ToolbarPosition {
    /**
     * @brief Main Toolbar button positions.
     * These are static thorough the program run time.
     */
    enum MainToolbarPosition {
        NewDltFile      = 0,
        OpenDltFile     = 1,
        Clear           = 2,
        SaveDltFile     = 3,
        SaveProjectFile = 4,
        // Separator    = 5,
        ConnectAll      = 6,
        DisconnectAll   = 7,
        // Separator    = 8,
        Settings        = 9,
        // Separator    = 10,
        AutoScroll      = 11
    };

    /**
     * @brief Search Toolbar button positions
     * Please note! Find Previos/Next will be shifted
     * right by one position after constructor, because
     * the textbox is added! So, if you want to use this
     * enum to identify these actions later, you need to use
     * SearchToolbarPosition::FindXXX + 1.
     */
    enum SearchToolbarPosition {
        Search          = 0,
        Regexp          = 1,
        SearchList      = 2,
        // Separator    = 3,
        FindPrevious    = 4,
        FindNext        = 5
    };
}

extern "C"
{
#include "dlt_common.h"
}

namespace Ui {
    class MainWindow;
}

struct EcuTree;
class QDltExporter;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = 0);
    ~MainWindow();

    // Public methods for status checking
    bool isBackgroundOperationInProgress() const;

private:
    struct ConfigurableShortcut {
        QString label;
        QString settingKey;
        QAction *action;
        QShortcut *shortcut;
    };

    QList<ConfigurableShortcut> configurableShortcuts() const;
    void setupSortByTimestampToolbarButton();

    Ui::MainWindow *ui;
    /* Timer for connecting to ECUs */
    QTimer timer;

    /* Timer for draw Event */
    QTimer drawTimer;

    QDltControl qcontrol;
    QFile outputfile;
    bool outputfileIsTemporary;
    bool outputfileIsFromCLI;
    CTableModel *m_tableModel;
    CSearchTableModel *m_searchtableModel;
    CQDltFileMessageStoreAdapter m_messageStore;
    CIndexService m_indexService;
    CDecodeCacheService m_decodeCacheService;
    WorkingDirectory workingDirectory;
    bool filterIsChanged;
    bool m_suppressPluginSelectionRefresh = false;
    bool m_suppressPluginAutoload = false;

    //Maps to hold the filter values - findFilteredLines() & MarkedMessages
    QMap<QString, int> filterCountMap;
    int totalMessages;

    /* Status line items */
    QLabel *statusFilename;
    QLabel *statusFileError;
    QLabel *statusFileVersion;
    QLabel *statusBytesReceived;
    QLabel *statusByteErrorsReceived;
    QLabel *statusSyncFoundReceived;
    QProgressBar *statusProgressBar;

    unsigned long totalBytesRcvd;
    unsigned long totalByteErrorsRcvd;
    unsigned long totalSyncFoundRcvd;

    /* Search */
    CSearchDialog *m_searchDlg;
    QShortcut *m_shortcut_searchnext;
    QShortcut *m_shortcut_searchprev;
    SearchForm* searchInput;

    /* CRLF Filter Window */
    CrlfFilterWindow *m_crlfFilterWindow;

    /* Shortcuts */
    QShortcut *copyPayloadShortcut;
    QShortcut *markShortcut;
    QShortcut *nextMarkedShortcut;
    QShortcut *prevMarkedShortcut;

    /* Export */
    ExporterDialog exporterDialog;
    QPointer<QDltExporter> activeExporterThread;

    /* Settings dialog containing also the settings parameter itself */
    SettingsDialog *settingsDlg;
    QDltSettingsManager *settings;

    /* Update Checker class for automatic pop up for new updates*/
    UpdateChecker *updChecker;

    /* injections */
    QString injectionAplicationId;
    QString injectionContextId;
    QString injectionServiceId;
    QString injectionData;
    bool injectionDataBinary;

    /* Toggle buttons */
    QAction *scrollButton;

    QList<QAction *> m_searchActions;

    QTableView *m_searchresultsTable;

    /* Autoload plugins configuration */
    QStringList autoloadPluginsVersionEcus;
    QStringList autoloadPluginsVersionStrings;

    /* String List Containing Search History */
    enum { MaxSearchHistory = 20 };
    QAction *searchHistoryActs[MaxSearchHistory];
    QStringList searchHistory;

    /* Recent files */
    enum { MaxRecentFiles = 5 };
    QAction *recentFileActs[MaxRecentFiles];
    QStringList recentFiles;

    /* Recent projects */
    enum { MaxRecentProjects = 5 };
    QAction *recentProjectActs[MaxRecentProjects];
    QStringList recentProjects;

    /* Recent filters */
    enum { MaxRecentFilters = 5 };
    QAction *recentFiltersActs[MaxRecentFilters];
    QStringList recentFilters;

    /* Recent hostnames and ports */
    enum { MaxRecentHostnames = 10 };
    QStringList recentHostnames;
    enum { MaxRecentPorts = 10 };
    QStringList recentIPPorts;
    QStringList recentUDPPorts;
    QString recentEthIF;
    QStringList recent_multicastAddresses;

    /* for UDP live receive functions */
    QHostAddress UDPsender; // in readdatagramm
    quint16 senderPort; // in readdatagramm

    /* used in ::read() */
    QByteArray data;
    QDltMsg qmsg;

    /* dlt-file Indexer with cancel cabability */
    DltFileIndexer *dltIndexer;

    /* Color for blinking 'Apply changes'-button */
    QColor pulseButtonColor;

    bool isSearchOngoing;

    /* DLT File opened only Read only */
    bool isDltFileReadOnly;

    bool m_liveFilterRefreshInProgress{false};
    bool m_resumeDrawTimerAfterFilter{false};

    /* flag for enabled / disabled status of plugins */
    bool pluginsEnabled;

    /* flag for enabled / disabled status of filters */
    bool filtersEnabled;

    /* keep the target version string submited by the target for internal use */
    QString target_version_string;

    QList<unsigned long int> selectedMarkerRows;

    //values to carry the logLevel and traceStatus : Edit All Log Levels
    int logLevel = 0;
    int traceStatus = 0;
    bool markedRowCacheValid = false;
    QVector<int> markedRowsInView;

    bool isLiveLoggingActive() const;

    bool manualMarkerUnionEnabled() const;
    void updateManualMarkerUnionInFilter();
    void clearManualMarkerUnionInFilter();

    void invalidateMarkedRowCache();
    void rebuildMarkedRowCache();

    /* functions called in constructor */
    void initState();
    void initView();
    void initSignalConnections();
    void initFileHandling();
    void initSearchTable();

    /* general functions */

    void openSupportedFile(const QString& path);

    void getSelectedItems(EcuItem **ecuitem,ApplicationItem** appitem,ContextItem** conitem);
    void reloadLogFile(bool update=false, bool multithreaded = true);
    void populateEcusTree(EcuTree&& ecuTree);

    void reloadLogFileDefaultFilter();

    void exportSelection(bool ascii,bool file,QDltExporter::DltExportFormat format);
    /* Exports search results from the search table view to clipboard or file in various formats. For clipboard operations: uses selected rows only and for file export operations: always exports all rows. */
    void exportSelection_searchTable(QDltExporter::DltExportFormat format, const QString& fileName = QString());
    bool isExportInProgress() const;
    bool startExportThread(QDltExporter *exporterThread, QModelIndexList *ownedSelection = nullptr);
    void stopExportIfRunning();

    void ControlServiceRequest(EcuItem* ecuitem, uint32_t service_id);
    void SendInjection(EcuItem* ecuitem);

    void controlMessage_SendControlMessage(EcuItem* ecuitem,DltMessage &msg, QString appid, QString contid);
    void controlMessage_WriteControlMessage(DltMessage &msg, QString appid, QString contid);
    void controlMessage_SetLogLevel(EcuItem* ecuitem, QString app, QString con,int log_level);
    void controlMessage_SetDefaultLogLevel(EcuItem* ecuitem, int status);
    void controlMessage_SetTraceStatus(EcuItem* ecuitem,QString app, QString con,int status);
    void controlMessage_SetDefaultTraceStatus(EcuItem* ecuitem, int status);
    void controlMessage_SetVerboseMode(EcuItem* ecuitem, int mode);
    void controlMessage_SetTimingPackets(EcuItem* ecuitem, bool enable);
    void controlMessage_GetSoftwareVersion(EcuItem* ecuitem);
    void controlMessage_GetLogInfo(EcuItem* ecuitem);
    void controlMessage_ReceiveControlMessage(EcuItem *ecuitem, const QDltMsg &msg);
    void controlMessage_SetContext(EcuItem *ecuitem, QString apid, QString ctid,QString ctdescription,int log_level,int trace_status);
    void controlMessage_SetApplication(EcuItem *ecuitem, QString apid, QString appdescription);
    void controlMessage_Marker();

    void filterDialogRead(FilterDialog &dlg,FilterItem* item);
    void filterDialogWrite(FilterDialog &dlg,FilterItem* item);
    void filterUpdate();

    void loadPlugins();
    void updatePluginsECUList();
    void updatePlugins();
    bool updatePlugin(PluginItem *item);
    void versionString(const QDltMsg &msg);
    void pluginsAutoload(QString version);

    void connectECU(EcuItem *ecuitem,bool force = false);
    void disconnectECU(EcuItem *ecuitem);
    void checkConnectionState();
    void read(EcuItem *ecuitem);
    bool writeLiveMessage(EcuItem *ecuitem, QDltMsg &message);
    void updateIndex();
    void drawUpdatedView();

    void syncCheckBoxesAndMenu();

    void updateRecentFileActions();
    void setCurrentFile(const QString &fileName);
    void removeCurrentFile(const QString &fileName);
    void createsplitfile();

    void updateRecentProjectActions();
    void setCurrentProject(const QString &projectName);
    void removeCurrentProject(const QString &projectName);

    void updateRecentFiltersActions();
    void setCurrentFilters(const QString &filtersName);
    void removeCurrentFilters(const QString &filtersName);

    void setCurrentHostname(const QString &hostName);
    void setCurrentMCAddress(const QString &mcastaddress);
    void setCurrentIPPort(const QString &portName);
    void setCurrentUDPPort(const QString &portName);
    void setCurrentEthIF(const QString &EthIfName);
    void setMcast(bool mcast);
    void setInterfaceTypeSelection(int selectindex);

    void sendUpdates(EcuItem* ecuitem);

    bool anyFiltersEnabled();

    bool openDltFile(QStringList fileName);
    bool openDlpFile(QString filename);
    bool openDlfFile(QString filename, bool replace);

    void appendDltFile(const QString &fileName);

    void commandLineConvertToASCII();
    void commandLineConvertToDLT();
    void commandLineConvertToUTF8();
    void commandLineConvertToCSV();
    void commandLineConvertToDLTDecoded();

    void commandLineExecutePlugin(QString name, QString cmd, QStringList params);

    void iterateDecodersForMsg(QDltMsg &, int triggeredByUser);

    /* return IP connection type as QString */
    QString GetConnectionType(int iTypeNumber);

    QStringList getAvailableSerialPorts();
    QStringList getAvailableIPPorts() {return { "3490"};} // DLT standard port
    QStringList getAvailableUDPPorts() {return { "3490"};} // DLT standard port
    QStringList getAvailableNetworkInterfaces();

    void deleteactualFile();

    int nearest_line(int line);
    bool jump_to_line(int line);

 /**
     * @brief ErrorMessage
     * @param String which is shown as MessageBox, if we are not in silent mode.
     *  In Silent Mode, it is printed on the console, which only works in Windows DEbug or under Linux Shells
     *
     */
    void ErrorMessage(QMessageBox::Icon level, QString title,  QString message);
    void showPluginLoadConfigError(const QString& pluginName, const QString& error, bool silentMode);

    void clearSelection();
    void saveSelection();
    void restoreSelection(bool scrollToSelection = true);
    QList<int> previousSelection;

    /* default filters */
    void resetDefaultFilter();

    void writeDLTMessageToFile(const QByteArray& bufferHeader, std::string_view payload,
                               const EcuItem* ecuitem);

    //File Splitting Settings
    QStringList outputFilePath;
    /* original PCAP/MF4 files shown in the status bar instead of the temporary DLT file */
    QStringList importSourceNames;
    QStringList importPendingNames; // files of the running import, committed to importSourceNames only on success
    void setActiveLog(const QStringList &files);
    void updateStatusFilename();
    QPointer<QDltImporter> m_importer; // running import thread, if any
    bool isImportRunning() const { return m_importer && m_importer->isRunning(); }
    void startImport(const QStringList &files, bool clear);



    //! Recomputes filterCountMap; returns false if the user cancelled the progress dialog.
    bool findFilteredLines();


protected:
    void keyPressEvent ( QKeyEvent * event ) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private slots:
    void reloadLogFileProgressMax(int num);
    void reloadLogFileProgress(int num);
    void reloadLogFileProgressText(QString text);
    void progress(QString,int status,int progress);
    void clipboard(QString);
    void reloadLogFileVersionString(QString ecuId, QString version);
    void reloadLogFileFinishIndex();
    void reloadLogFileFinishFilter();
    void reloadLogFileFinishDefaultFilter();
    void onIndexerRunFinished();
    void triggerPluginsAutoload();

    void onTableViewSelectionChanged(const QItemSelection & selected, const QItemSelection & deselected);
    void onSearchresultsTableSelectionChanged(const QItemSelection & selected, const QItemSelection & deselected);

    void on_tableView_customContextMenuRequested(QPoint pos);
    void on_tableView_SearchIndex_customContextMenuRequested(QPoint pos);
    void on_pluginWidget_customContextMenuRequested(QPoint pos);
    void on_filterWidget_customContextMenuRequested(QPoint pos);
    void on_configWidget_customContextMenuRequested(QPoint pos);

    // file explorer tab slots
    void on_tabExplore_fileOpenRequested(const QString &path);
    void on_tabExplore_fileAppendRequested(const QString &path);
    void on_tabExplore_filesOpenRequest(const QStringList &dltPaths);
    void on_tabExplore_filesAppendRequest(const QStringList &paths);

    void on_configWidget_itemSelectionChanged();
    void on_pluginWidget_itemSelectionChanged();
    void on_filterWidget_itemSelectionChanged();

    void on_filterWidget_itemClicked(QTreeWidgetItem *item, int column);

    void on_pluginWidget_itemExpanded(QTreeWidgetItem* item);

    void onPluginWidgetPluginPriorityChanged(const QString name, int prio);

// File methods

private slots:

    void on_action_menuFile_New_triggered();
    void on_action_menuFile_SaveAs_triggered();
    void on_action_menuFile_Import_DLT_Stream_with_Serial_Header_triggered();
    void on_action_menuFile_Import_DLT_Stream_triggered();
    void on_action_menuFile_Settings_triggered();
    void on_action_menuFile_Open_triggered();
    void on_actionAppend_triggered();
    void on_actionExport_triggered();
    void on_action_menuFile_DLTFilesize_triggered();
    void on_actionSplitDLTFile_triggered(); //Split DLT Files


public slots:

    void onNewTriggered(QString fileName);
    void SplitTriggered(QString fileName);
    void onOpenTriggered(QStringList filenames);
    void onSaveAsTriggered(QString fileName);
    bool on_action_menuFile_Clear_triggered();
    void on_action_menuFile_Quit_triggered();
    void on_actionFindNext();
    void mark_unmark_lines();
    void unmark_all_lines();
    void goto_next_marked_line();
    void goto_prev_marked_line();
    void filterIndexStart();
    void filterIndexEnd();
    void splitLogsEcuid();
    void showCrlfMessages();

private slots:

    // Search methods
    void on_action_menuSearch_Find_triggered();

    void searchTableRenewed();
    void searchtable_cellSelected(QModelIndex index);

    // Project methods
    void on_action_menuProject_Save_triggered();
    void on_action_menuProject_Open_triggered();
    void on_action_menuProject_New_triggered();

    // Help methods
    void on_action_menuHelp_Info_triggered();
    void on_actionSubmit_Feedback_triggered();
    void on_action_menuHelp_Command_Line_triggered();
    void on_actionShortcuts_List_triggered();
    void on_actionCheck_For_Latest_Updates_triggered();

    // Config methods
    void on_action_menuConfig_Context_Delete_triggered();
    void on_action_menuConfig_Context_Edit_triggered();
    void on_action_menuConfig_Context_Add_triggered();
    void on_action_menuConfig_Application_Delete_triggered();
    void on_action_menuConfig_Application_Edit_triggered();
    void on_action_menuConfig_Application_Add_triggered();
    void on_action_menuConfig_ECU_Edit_triggered();
    void on_action_menuConfig_ECU_Delete_triggered();
    void on_action_menuConfig_ECU_Add_triggered();
    void on_action_menuConfig_Collapse_All_ECUs_triggered();
    void on_action_menuConfig_Expand_All_ECUs_triggered();
    void on_action_menuConfig_Disconnect_triggered();
    void on_action_menuConfig_Connect_triggered();
    void on_action_menuConfig_Delete_All_Contexts_triggered();
    void onActionMenuConfigCopyPayloadToClipboardTriggered();
    void on_action_menuConfig_Copy_to_clipboard_triggered();
    void onActionMenuConfigCopyJiraToClipboardTriggered();
    void onActionMenuConfigCopyJiraHeadToClipboardTriggered();
    void onActionMenuConfigSearchTableCopyToClipboardTriggered();
    void onActionMenuConfigSearchTableCopyPayloadToClipboardTriggered();
    void onActionMenuConfigSearchTableCopyJiraToClipboardTriggered();
    void onActionMenuConfigSearchTableCopyJiraHeadToClipboardTriggered();
    void onActionMenuConfigSearchTableExportDltTriggered();

    void onActionMenuConfigSaveAllECUsTriggered();

    // DLT methods
    void on_action_menuDLT_Send_Injection_triggered();
    void on_action_menuDLT_Get_Local_Time_2_triggered();
    void on_action_menuDLT_Get_Software_Version_triggered();
    void on_action_menuDLT_Reset_to_Factory_Default_triggered();
    void on_action_menuDLT_Store_Config_triggered();
    void on_action_menuDLT_Set_All_Log_Levels_triggered();
    void on_action_menuDLT_Set_Log_Level_triggered();
    void on_action_menuDLT_Set_Default_Log_Level_triggered();
    void on_action_menuDLT_Get_Default_Log_Level_triggered();
    void on_action_menuDLT_Get_Log_Info_triggered();
    void on_action_menuDLT_Edit_All_Log_Levels_triggered();

    // Filter methods
    void on_action_menuFilter_Load_triggered();
    void on_action_menuFilter_Save_As_triggered();
    void on_action_menuFilter_Delete_triggered();
    void on_action_menuFilter_Edit_triggered();
    void on_action_menuFilter_Add_triggered();
    void on_action_menuFilter_Clear_all_triggered();
    void on_action_menuFilter_Duplicate_triggered();
    void on_action_menuFilter_Append_Filters_triggered();
    void onactionmenuFilter_SetAllActiveTriggered();
    void onactionmenuFilter_SetAllInactiveTriggered();
    void on_actionFiltered_Message_Count_triggered();

    // Plugin methods
    void on_action_menuPlugin_Hide_triggered();
    void on_action_menuPlugin_Show_triggered();
    void on_action_menuPlugin_Edit_triggered();
    void action_menuPlugin_Enable_triggered();
    void on_action_menuPlugin_Disable_triggered();

    //Rename
    void indexDone();
    void indexStart();
    void filterAdd();
    void filterAddTable();
    void connected();
    void disconnected();
    void error(QAbstractSocket::SocketError);
    void readyRead();
    void timeout();
    void connectAll();
    void disconnectAll();
    void applySettings();
    void updateScrollButton();
    void openRecentFile();
    void openRecentProject();
    void openRecentFilters();
    void applyConfigEnabled(bool enabled);
    void stateChangedIP(QAbstractSocket::SocketState socketState);
    void stateChangedSerial(bool dsrChanged);
    void sectionInTableDoubleClicked(int logicalIndex);
    void on_actionJump_To_triggered();
    void on_actionAutoScroll_triggered(bool checked);
    void on_actionConnectAll_triggered();
    void on_actionDisconnectAll_triggered();

    // Config Items
    void on_applyConfig_clicked();
    void on_tabWidget_currentChanged(int index);

    void on_actionDefault_Filter_Reload_triggered();

    void on_actionDefault_Filter_Create_Index_triggered();

    void on_pushButtonDefaultFilterUpdateCache_clicked();

    void on_actionMarker_triggered();

    void on_actionToggle_PluginsEnabled_triggered(bool checked);
    void on_actionToggle_FiltersEnabled_triggered(bool checked);
    void on_actionToggle_SortByTimeEnabled_triggered(bool checked);
    void on_actionSort_By_Timestamp_triggered(bool checked);

    void on_checkBoxFilterRange_stateChanged(int arg1);

    void on_lineEditFilterStart_textChanged(const QString &arg1);

    void on_lineEditFilterEnd_textChanged(const QString &arg1);

    void on_comboBoxFilterSelection_currentTextChanged(const QString &arg1);

public slots:
    // this slot is required because it is implicitly used in qdltcontrol
    void sendInjection(int index,QString applicationId,QString contextId,int serviceId,QByteArray data);
    void filterOrderChanged();
    void filterCountChanged();
    void jumpToMsgSignal(int index);
    void markerSignal();
    void connectEcuSignal(int index);
    void disconnectEcuSignal(int index);
    void connectAllEcuSignal();
    void disconnectAllEcuSignal();
    void reopenFileSignal();

    void controlMessage_Timezone(int timezone, unsigned char dst);
    void controlMessage_UnregisterContext(QString ecuId,QString appId,QString ctId);

    //History Slots
    void onAddActionToHistory();
    void onSearchProgressChanged(bool isInProgress);

    void handleImportResults(const QString &);
    void handleExportResults(const QString &);

public:

    /* Project configuration containing ECU/APP/Context/Filter/Plugin configuration */
    Project project;

    /* DLT file handling */
    QDltFile qfile;

    /* Loading and handling all plugins */
    QDltPluginManager pluginManager;

    QDltDefaultFilter defaultFilter;

    QStringList openFileNames;

    /* store startLoggingDateTime when logging first data */
    QDateTime startLoggingDateTime;

    /* Getter for version string - used by plugins */
    Q_INVOKABLE QString getTargetVersionString() const { return target_version_string; }

signals:
    void dltFileLoaded();
};

#endif // MAINWINDOW_H
