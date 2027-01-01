#include "include/ui/mainwindow.h"
#include "include/ui/mainWindow/MainWindowInternal.h"

#include <QApplication>
#include "include/ui/setting/ThemeManager.hpp"
#include "include/configs/outbounds/autoselector.h"
#include "include/engine/services/ProfileService.h"
#include "include/database/ProfilesRepo.h"
#include <QClipboard>
#include <QScopedValueRollback>
#include <QItemSelectionModel>
#include <QMenu>
#include <QToolButton>
#include <QLabel>
#include <QVBoxLayout>
#include <utility>

#include "include/database/GroupsRepo.h"
#include "include/global/RunningProfiles.hpp"
#include "include/ui/mainWindow/MainWindowInternal.h"
#include "include/ui/utils/ProfilesFilterProxyModel.h"
#include "include/ui/utils/ProfilesTableModel.h"
#include "include/ui/utils/LucideIcon.h"
#include "include/ui/utils/ShellColors.h"
#include <QScrollArea>
#include "include/ui/utils/ServerListView.h"
#include "include/ui/utils/ProfileBoard.h"
#include "include/ui/utils/HomeBar.h"
#include <QHBoxLayout>
#include <QLineEdit>
#include "include/ui/widget/SettingsPage.h"
#include "include/ui/widget/SubscriptionInfoCard.hpp"
#include "include/ui/widget/ConnectCard.h"

// The Home page shows every subscription with its configs underneath. It only mirrors the repos: picking a row
// selects the same profile in the (now hidden) profiles table, so every existing action keeps working unchanged.

void MainWindow::setupServerList() {
    serverModel = new ServerListModel(this);
    serverList = new ServerListView(ui->pageHome);
    serverList->setModel(serverModel);
    serverList->setShowDetails(Configs::dataManager->settingsRepo->home_card_details);
    ui->pageHomeLayout->addWidget(serverList);
    ui->splitter->hide();

    m_serverSyncTimer = new QTimer(this);
    m_serverSyncTimer->setSingleShot(true);
    m_serverSyncTimer->setInterval(60);
    connect(m_serverSyncTimer, &QTimer::timeout, this, [this] {
        const auto pending = std::exchange(m_serverSync, ServerSync::None);
        if (pending == ServerSync::Groups) {
            serverModel->reloadGroups();
        } else if (pending == ServerSync::Rows) {
            serverModel->syncAll();
        }
        // A reset collapses everything; the current group is always open so the active config is visible.
        // Only a change of the current group opens it again: a reload (they come with every status update while connected)
        // must not undo the user closing it.
        const int current = Configs::dataManager->settingsRepo->current_group;
        if (current != m_serverLastGroup) {
            m_serverLastGroup = current;
            m_serverExpanded.insert(current);
        }
        for (const int gid : std::as_const(m_serverExpanded)) serverList->expandGroup(gid);
    });

    connect(serverList, &QTreeView::expanded, this, [this](const QModelIndex &idx) { m_serverExpanded.insert(serverModel->groupIdAt(idx)); });
    // Only a click on the header collapses a group for good; model resets and relayouts must not forget it.
    connect(serverList, &ServerListView::groupToggled, this, [this](int gid, bool open) {
        if (open) m_serverExpanded.insert(gid);
        else m_serverExpanded.remove(gid);
    });
    connect(serverList->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] { syncServerSelectionToTable(); });
    connect(serverList, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        showServerListMenu(serverList->indexAt(pos), serverList->viewport()->mapToGlobal(pos));
    });

    connect(serverList, &ServerListView::groupRefreshClicked, this, [this](int gid) {
        selectGroupInList(gid);
        const auto group = Configs::dataManager->groupsRepo->GetGroup(gid);
        if (group && !group->url.isEmpty()) ui->menu_update_subscription->trigger();
    });
    connect(serverList, &ServerListView::groupTestClicked, this, [this](int gid) {
        // Every config of the group, also those a search is hiding.
        const auto group = Configs::dataManager->groupsRepo->GetGroup(gid);
        if (!group) return;
        const auto ids = group->Profiles();
        if (!ids.isEmpty()) runUrlTestsWithExit(ids);
    });
    connect(serverList, &ServerListView::groupInfoClicked, this, [this](int gid) {
        selectGroupInList(gid);
        const auto group = Configs::dataManager->groupsRepo->GetGroup(gid);
        // A subscription that sent details or an announcement opens them; "Edit group" is one click away from there.
        if (group && !group->url.isEmpty() && (group->sub_info.valid || !group->sub_info.announce.trimmed().isEmpty())) {
            SubscriptionInfoCard::showGroupDetails(group, this, [this] { ui->actionEdit_Group->trigger(); });
            scheduleServerListSync(false);
            return;
        }
        ui->actionEdit_Group->trigger();
    });
    connect(serverList, &ServerListView::profileInfoClicked, this, [this](int, int) { ui->menu_edit->trigger(); });
    connect(serverList, &ServerListView::profileTestClicked, this, [this](int, int profileId) { runUrlTestsWithExit({profileId}); });
    connect(serverList, &ServerListView::profileActivated, this, [this](int, int profileId) {
        if (select_mode) {
            finish_select_mode(profileId);
            return;
        }
        ui->menu_start->trigger();
    });

    m_serverExpanded.insert(Configs::dataManager->settingsRepo->current_group);
    for (const int gid : std::as_const(m_serverExpanded)) serverList->expandGroup(gid);
}

int MainWindow::homeLayout() const {
    const auto &settings = Configs::dataManager->settingsRepo;
    return settings->home_table_view ? 2 : settings->home_cards_view ? 1 : 0;
}

void MainWindow::setHomeLayout(int layout) {
    auto &settings = *Configs::dataManager->settingsRepo;
    settings.home_table_view = layout == 2;
    settings.home_cards_view = layout == 1;
    settings.Save();
    applyHomeView();
}

void MainWindow::setupHomeBoard(QWidget *body, QVBoxLayout *layout) {
    profileBoard = new ProfileBoard(serverList, serverModel, body);
    homeToolbar = new HomeToolbar(body);
    homeSearch = homeToolbar->search();
    layout->addWidget(homeToolbar);

    connect(homeToolbar, &HomeToolbar::viewPicked, this, &MainWindow::setHomeLayout);
    connect(homeSearch, &QLineEdit::textChanged, this, [this](const QString &text) {
        // Take the pending reload before reset signals can queue more work.
        // Keep the timer running to handle current-group changes and expansion.
        const bool pendingReload = m_serverSync == ServerSync::Groups;
        if (pendingReload) m_serverSync = ServerSync::None;
        const bool reloaded = serverModel->setFilter(text);
        if (pendingReload && !reloaded) m_serverSync = ServerSync::Groups;
        for (const int gid : std::as_const(m_serverExpanded)) serverList->expandGroup(gid);
    });
    connect(homeToolbar, &HomeToolbar::sortClicked, this, [this] { sortCurrentGroup({GroupSortMethod::ByLatency, false}); });
    connect(homeToolbar, &HomeToolbar::autoClicked, this, &MainWindow::startAutoConnect);
    connect(homeToolbar, &HomeToolbar::filterPicked, this, [this](int i) {
        serverModel->setStatusFilter(static_cast<ServerListModel::StatusFilter>(i));
        for (const int gid : std::as_const(m_serverExpanded)) serverList->expandGroup(gid);
    });
    connect(homeToolbar, &HomeToolbar::selectAllClicked, this, [this] {
        profileBoard->selectAll();
        homeToolbar->setAllSelected(profileBoard->picking() && profileBoard->allSelected());
    });
    connect(homeToolbar, &HomeToolbar::testClicked, this, [this] {
        // A picked set is tested on its own; otherwise everything the filter leaves.
        auto ids = profileBoard->selectedIds();
        if (ids.size() < 2) ids = profileBoard->shownIds();
        if (!ids.isEmpty()) runUrlTestsWithExit(ids);
    });
    connect(profileBoard, &ProfileBoard::menuRequested, this, &MainWindow::showServerListMenu);
    connect(profileBoard, &ProfileBoard::sortRequested, this, [this](int gid, bool byLatency) {
        sortGroupBy(gid, byLatency ? GroupSortMethod::ByLatency : GroupSortMethod::ByName);
    });
}

void MainWindow::applyHomeView() {
    const int view = homeLayout();
    // List actions use the table selection. Flush its debounced filters before mapping rows.
    if (profileFilterButton) {
        profileFilterButton->setChecked(false);
        if (m_filterRefreshDebounce) m_filterRefreshDebounce->stop();
        applyProfileFilters();
        syncServerSelectionToTable();
    }
    // The profiles table only backs the actions now; none of the three views shows it.
    ui->splitter->hide();
    serverList->setVisible(view == 0);
    if (view != 0) profileBoard->setMode(view == 2 ? ProfileBoard::Mode::Table : ProfileBoard::Mode::Cards);
    profileBoard->setVisible(view != 0);
    homeToolbar->setView(view);
    // Null while the window is still being built; the page reads the layout when it is made.
    if (auto *page = findChild<SettingsPage *>()) page->setHomeLayout(view);
}

void MainWindow::scheduleServerListSync(bool structural) {
    if (serverModel == nullptr || m_serverSyncTimer == nullptr) return;
    if (structural) m_serverSync = ServerSync::Groups;
    else if (m_serverSync == ServerSync::None) m_serverSync = ServerSync::Rows;
    m_serverSyncTimer->start();
}

void MainWindow::selectGroupInList(int gid) {
    if (const auto idx = serverModel->indexOfGroup(gid); idx.isValid()) {
        serverList->selectionModel()->setCurrentIndex(idx, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    }
}

void MainWindow::syncServerSelectionToTable() {
    if (m_syncingServerSelection || serverModel == nullptr) return;
    const QScopedValueRollback guard(m_syncingServerSelection, true);

    auto *selection = serverList->selectionModel();
    // The actions work on one group, so a selection never spans two: the group just clicked wins.
    int keep = selection->isSelected(selection->currentIndex()) ? serverModel->groupIdAt(selection->currentIndex()) : -1;
    QItemSelection others;
    for (const QModelIndex &idx : selection->selectedIndexes()) {
        if (ServerListModel::isGroup(idx)) continue;
        if (keep < 0) keep = serverModel->groupIdAt(idx);
        else if (serverModel->groupIdAt(idx) != keep) others.select(idx, idx);
    }
    if (!others.isEmpty()) selection->select(others, QItemSelectionModel::Deselect | QItemSelectionModel::Rows);

    int gid = -1;
    int groupOnly = -1;
    QList<int> ids;
    for (const QModelIndex &idx : selection->selectedIndexes()) {
        if (ServerListModel::isGroup(idx)) {
            if (groupOnly < 0) groupOnly = serverModel->groupIdAt(idx);
            continue;
        }
        const int g = serverModel->groupIdAt(idx);
        if (gid < 0) gid = g;
        if (g == gid) ids << idx.data(ServerListModel::ProfileIdRole).toInt();
    }
    if (gid < 0) gid = groupOnly;
    if (gid < 0) {
        if (profilesTableModel != nullptr) ui->profilesTableView->selectionModel()->clearSelection();
        return;
    }

    if (gid != Configs::dataManager->settingsRepo->current_group) {
        ui->tabWidget->setCurrentIndex(groupId2TabIndex(gid));
    }
    if (profilesTableModel == nullptr || profilesFilterModel == nullptr) return;

    QList<int> rows;
    for (const int id : ids) {
        const int sourceRow = profilesTableModel->indexOfProfile(id);
        if (sourceRow < 0) continue;
        if (const int proxyRow = profilesFilterModel->toProxyRow(sourceRow); proxyRow >= 0) rows << proxyRow;
    }
    if (rows.isEmpty()) ui->profilesTableView->selectionModel()->clearSelection();
    else selectProfileRows(rows);
}

void MainWindow::sortGroupBy(int gid, GroupSortMethod::GroupSortMethod method) {
    selectGroupInList(gid);
    const auto group = Configs::dataManager->groupsRepo->GetGroup(gid);
    if (!group) return;
    // The same key again flips the direction.
    GroupSortAction action{method, false};
    if (group->sort.method == method) action.descending = !group->sort.descending;
    sortCurrentGroup(action);
}

void MainWindow::setupSelectionBar() {
    auto *bar = new SelectionBar(ui->pageHome);
    connect(bar, &SelectionBar::testClicked, this, [this] {
        if (const auto ids = profileBoard->selectedIds(); !ids.isEmpty()) runUrlTestsWithExit(ids);
    });
    connect(bar, &SelectionBar::copyClicked, ui->menu_copy_links, &QAction::trigger);
    connect(bar, &SelectionBar::moveClicked, this, [this](const QPoint &pos) {
        fillMoveToGroupMenu();
        ui->menu_move_to_group->popup(pos);
    });
    connect(bar, &SelectionBar::deleteClicked, ui->menu_delete, &QAction::trigger);
    connect(bar, &SelectionBar::moreClicked, this, [this](const QPoint &pos) {
        for (const QModelIndex &index : serverList->selectionModel()->selectedIndexes()) {
            if (ServerListModel::isGroup(index)) continue;
            showServerListMenu(index, pos);
            return;
        }
    });
    connect(bar, &SelectionBar::clearClicked, serverList->selectionModel(), &QItemSelectionModel::clearSelection);

    const auto update = [this, bar] {
        const bool picking = profileBoard->picking();
        bar->setCount(picking ? static_cast<int>(profileBoard->selectedIds().size()) : 0);
        homeToolbar->setAllSelected(picking && profileBoard->allSelected());
    };
    connect(serverList->selectionModel(), &QItemSelectionModel::selectionChanged, bar, update);
    connect(profileBoard, &ProfileBoard::pickingChanged, bar, update);
    // A reset drops the selection without saying so.
    connect(serverModel, &QAbstractItemModel::modelReset, bar, update, Qt::QueuedConnection);
}

void MainWindow::startAutoConnect() {
    const int gid = Configs::dataManager->settingsRepo->current_group;
    const auto group = Configs::dataManager->groupsRepo->GetGroup(gid);
    if (!group) return;
    int selectorId = -1;
    bool hasMembers = false;
    for (const int id : group->Profiles()) {
        const auto profile = Configs::dataManager->profilesRepo->GetProfile(id);
        if (!profile) continue;
        if (profile->type != QLatin1String("autoselector")) hasMembers = true;
        else if (selectorId < 0 && profile->AutoSelector()->gids == QList<int>{gid}) selectorId = id;
    }
    if (!hasMembers) {
        MessageBoxWarning(software_name, tr("This group has no configs to choose from."));
        return;
    }
    if (selectorId < 0) {
        const auto profile = Configs::ProfilesRepo::NewProfile(QStringLiteral("autoselector"));
        profile->outbound->name = tr("Auto");
        profile->AutoSelector()->gids = {gid};
        if (const auto error = Engine::ProfileService::Add(profile, gid)) {
            MessageBoxWarning(software_name, tr("Could not create the auto selector."));
            return;
        }
        selectorId = profile->id;
    }
    if (const auto running = runningSnapshot(); running != nullptr && running->id == selectorId) return;
    profile_start(selectorId);
}

void MainWindow::showServerListMenu(const QModelIndex &idx, const QPoint &globalPos) {
    if (!idx.isValid()) {
        ui->menu_profiles_space->popup(globalPos);
        return;
    }

    auto *selection = serverList->selectionModel();
    if (!selection->isSelected(idx)) selection->setCurrentIndex(idx, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);

    QMenu menu(this);
    const QColor fg = palette().color(QPalette::WindowText);
    const auto add = [&](const QString &iconName, const QString &text, QAction *action) {
        auto *entry = menu.addAction(Lucide::icon(iconName, fg, fg, 16), text);
        entry->setEnabled(action->isEnabled());
        connect(entry, &QAction::triggered, action, &QAction::trigger);
    };

    const auto addTo = [&](QMenu *target, const QString &iconName, const QString &text, QAction *action) {
        auto *entry = target->addAction(Lucide::icon(iconName, fg, fg, 16), text);
        entry->setEnabled(action->isEnabled());
        connect(entry, &QAction::triggered, action, &QAction::trigger);
    };
    const auto submenu = [&](const QString &iconName, const QString &text) {
        auto *sub = menu.addMenu(Lucide::icon(iconName, fg, fg, 16), text);
        return sub;
    };

    if (ServerListModel::isGroup(idx)) {
        const int gid = serverModel->groupIdAt(idx);
        const auto group = Configs::dataManager->groupsRepo->GetGroup(gid);
        menu.setTitle(group ? group->name : QString());
        {
            auto *test = submenu(QStringLiteral("zap"), tr("Test"));
            addTo(test, QStringLiteral("zap"), tr("URL test"), ui->actionUrl_Test_Group);
            addTo(test, QStringLiteral("gauge"), tr("Speed test"), ui->actionSpeedtest_Group);
            addTo(test, QStringLiteral("list-checks"), tr("Service check"), ui->actionService_Check_Group);
            addTo(test, QStringLiteral("globe"), tr("Exit IP"), ui->actionResolve_Out_IP);
            addTo(test, QStringLiteral("layers"), tr("Compound test"), ui->actionCompound_Test_Group);
            addTo(test, QStringLiteral("network"), tr("Resolve domains"), ui->menu_resolve_domain);
            test->addSeparator();
            addTo(test, QStringLiteral("square"), tr("Stop testing"), ui->menu_stop_testing);
            addTo(test, QStringLiteral("eraser"), tr("Clear results"), ui->menu_clear_test_result);
            auto *clean = submenu(QStringLiteral("eraser"), tr("Clean up"));
            addTo(clean, QStringLiteral("copy"), tr("Remove duplicates"), ui->menu_delete_repeat);
            addTo(clean, QStringLiteral("x"), tr("Remove unavailable"), ui->menu_remove_unavailable);
            addTo(clean, QStringLiteral("ban"), tr("Remove invalid"), ui->menu_remove_invalid);
            addTo(clean, QStringLiteral("shield-check"), tr("Remove insecure"), ui->menu_remove_insecure);
        }
        if (group && !group->url.isEmpty()) {
            add(QStringLiteral("refresh-cw"), tr("Update"), ui->menu_update_subscription);
            connect(menu.addAction(Lucide::icon(QStringLiteral("link"), fg, fg, 16), tr("Copy URL")), &QAction::triggered, this,
                    [url = group->url] { QApplication::clipboard()->setText(url); });
        }
        {
            // The sort the table's column headers gave: a click on the same key again flips the direction.
            auto *sort = submenu(QStringLiteral("arrow-up-down"), tr("Sort by"));
            const auto sortBy = [&](const QString &text, GroupSortMethod::GroupSortMethod method) {
                auto *entry = sort->addAction(text);
                entry->setCheckable(true);
                entry->setChecked(group && group->sort.method == method);
                connect(entry, &QAction::triggered, this, [this, gid, method] { sortGroupBy(gid, method); });
            };
            sortBy(tr("Name"), GroupSortMethod::ByName);
            sortBy(tr("Latency"), GroupSortMethod::ByLatency);
            sortBy(tr("Test result"), GroupSortMethod::ByTestResult);
            sortBy(tr("Type"), GroupSortMethod::ByType);
            sortBy(tr("Address"), GroupSortMethod::ByAddress);
            sortBy(tr("Traffic"), GroupSortMethod::ByTraffic);
            sort->addSeparator();
            auto *original = sort->addAction(tr("Restore original order"));
            connect(original, &QAction::triggered, this, [this, gid] {
                selectGroupInList(gid);
                restoreOriginalOrder();
            });
        }
        menu.addSeparator();
        if (group && !group->url.isEmpty()) add(QStringLiteral("refresh-cw"), tr("Update all subscriptions"), ui->actionUpdate_All_Subscriptions);
        add(QStringLiteral("pencil"), tr("Edit"), ui->actionEdit_Group);
        add(QStringLiteral("folders"), tr("New group"), ui->actionAdd_New_Group);
        add(QStringLiteral("folders"), tr("Manage groups"), ui->menu_manage_groups);
        add(QStringLiteral("play"), tr("Go to running profile"), ui->actionGo_to_Running_Profile);
        menu.addSeparator();
        add(QStringLiteral("clipboard-paste"), tr("Paste"), ui->menu_add_from_clipboard);
        menu.addSeparator();
        add(QStringLiteral("trash-2"), tr("Delete"), ui->actionDelete_Group);
        menu.exec(globalPos);
        return;
    }

    const auto running = runningSnapshot();
    const bool runningSelected = running != nullptr && get_now_selected_list().contains(running->id);
    add(runningSelected ? QStringLiteral("square") : QStringLiteral("play"), runningSelected ? tr("Stop") : tr("Start"),
        runningSelected ? ui->menu_stop : ui->menu_start);
    {
        auto *test = submenu(QStringLiteral("zap"), tr("Test"));
        addTo(test, QStringLiteral("zap"), tr("URL test"), ui->actionUrl_Test_Selected);
        addTo(test, QStringLiteral("gauge"), tr("Speed test"), ui->actionSpeedtest_Selected);
        addTo(test, QStringLiteral("list-checks"), tr("Service check"), ui->actionService_Check_Selected);
        addTo(test, QStringLiteral("globe"), tr("Exit IP"), ui->actionResolve_Selected_Out_IP);
        addTo(test, QStringLiteral("layers"), tr("Compound test"), ui->actionCompound_Test_Selected);
        addTo(test, QStringLiteral("network"), tr("Resolve domain"), ui->menu_resolve_selected);
        test->addSeparator();
        addTo(test, QStringLiteral("square"), tr("Stop testing"), ui->menu_stop_testing);
        addTo(test, QStringLiteral("eraser"), tr("Clear results"), ui->actionClear_Test_Result);
    }
    menu.addSeparator();
    add(QStringLiteral("pencil"), tr("Edit"), ui->menu_edit);
    add(QStringLiteral("copy"), tr("Duplicate"), ui->menu_clone);
    add(QStringLiteral("pin"), tr("Pin to top"), ui->menu_pin);
    fillMoveToGroupMenu();
    {
        auto *moveAction = menu.addMenu(ui->menu_move_to_group);
        moveAction->setText(tr("Move to group"));
        moveAction->setIcon(Lucide::icon(QStringLiteral("folders"), fg, fg, 16));
    }
    if (warpFinderTarget() != nullptr) add(QStringLiteral("globe"), tr("Find WARP endpoint"), ui->menu_find_warp_endpoint);
    menu.addSeparator();
    {
        auto *share = submenu(QStringLiteral("qr-code"), tr("Share"));
        addTo(share, QStringLiteral("qr-code"), tr("QR Code"), ui->menu_qr);
        addTo(share, QStringLiteral("link"), tr("Copy URL"), ui->menu_copy_links);
        addTo(share, QStringLiteral("link"), tr("Copy deep link"), ui->menu_copy_links_nkr);
        addTo(share, QStringLiteral("copy"), tr("Copy test result"), ui->actionCopy_Test_Result);
        share->addSeparator();
        addTo(share, QStringLiteral("file-code"), tr("Export config"), ui->menu_export_config);
    }
    add(QStringLiteral("clipboard-paste"), tr("Paste"), ui->menu_add_from_clipboard);
    add(QStringLiteral("check"), tr("Select all"), ui->menu_select_all);
    menu.addSeparator();
    add(QStringLiteral("eraser"), tr("Reset traffic"), ui->menu_reset_traffic);
    add(QStringLiteral("trash-2"), tr("Delete"), ui->menu_delete);
    menu.exec(globalPos);
}
