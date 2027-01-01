#include "include/ui/utils/HomeBar.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QShortcut>
#include <QToolButton>

#include "include/ui/setting/ThemeManager.hpp"
#include "include/ui/utils/LucideIcon.h"
#include "include/ui/utils/ShellColors.h"

namespace {
    constexpr int kToolHeight = 36;
    // Below this width Auto connect keeps only its icon, so the row never gets cut off.
    constexpr int kCompactBelow = 560;

    QColor onAccent(const QColor &accent) {
        return accent.lightness() < 160 ? QColor(Qt::white) : QColor(Qt::black);
    }

    QToolButton *toolButton(QWidget *parent, const QString &tip) {
        auto *button = new QToolButton(parent);
        button->setCursor(Qt::PointingHandCursor);
        button->setFocusPolicy(Qt::TabFocus);
        button->setToolTip(tip);
        button->setAccessibleName(tip);
        return button;
    }
}

HomeToolbar::HomeToolbar(QWidget *parent) : QWidget(parent) {
    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(10);

    m_search = new QLineEdit(this);
    m_search->setObjectName(QStringLiteral("homeSearch"));
    m_search->setPlaceholderText(QCoreApplication::translate("MainWindow", "Search configs"));
    m_search->setToolTip(QCoreApplication::translate("MainWindow", "Find configs by name, address or type"));
    m_search->setClearButtonEnabled(true);
    m_search->setFixedHeight(kToolHeight);
    m_search->setMinimumWidth(60);
    m_search->setMaximumWidth(320);
    auto *magnifier = m_search->addAction(QIcon(), QLineEdit::LeadingPosition);
    magnifier->setObjectName(QStringLiteral("magnifier"));
    auto *escape = new QShortcut(QKeySequence(Qt::Key_Escape), m_search);
    escape->setContext(Qt::WidgetShortcut);
    connect(escape, &QShortcut::activated, m_search, &QLineEdit::clear);
    row->addWidget(m_search, 1);
    row->addStretch(0);

    auto *capsule = new QFrame(this);
    capsule->setObjectName(QStringLiteral("toolCapsule"));
    capsule->setFixedHeight(kToolHeight);
    auto *tools = new QHBoxLayout(capsule);
    tools->setContentsMargins(3, 3, 3, 3);
    tools->setSpacing(2);
    const auto tool = [capsule, tools](const QString &tip) {
        auto *button = toolButton(capsule, tip);
        button->setFixedSize(32, 28);
        button->setIconSize(QSize(18, 18));
        tools->addWidget(button);
        return button;
    };
    m_filter = tool(QCoreApplication::translate("MainWindow", "Filter"));
    m_select = tool(QCoreApplication::translate("MainWindow", "Select all"));
    m_select->setCheckable(true);
    m_sort = tool(QCoreApplication::translate("MainWindow", "Sort by ping"));
    m_test = tool(QCoreApplication::translate("MainWindow", "Test latency"));
    auto *divider = new QFrame(capsule);
    divider->setObjectName(QStringLiteral("toolDivider"));
    divider->setFixedSize(1, 18);
    tools->addWidget(divider);
    m_view = tool(QString());
    row->addWidget(capsule);

    m_auto = toolButton(this, QCoreApplication::translate("MainWindow", "Connect to the best config of the current group, and switch when it stops working"));
    m_auto->setObjectName(QStringLiteral("primaryTool"));
    m_auto->setText(QCoreApplication::translate("MainWindow", "Auto connect"));
    m_auto->setFixedHeight(kToolHeight);
    m_auto->setIconSize(QSize(17, 17));
    m_auto->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    row->addWidget(m_auto);

    auto *menu = new QMenu(m_filter);
    auto *group = new QActionGroup(menu);
    const QStringList filters{QCoreApplication::translate("MainWindow", "All"), QCoreApplication::translate("MainWindow", "Working"),
                              QCoreApplication::translate("MainWindow", "Failed"), QCoreApplication::translate("MainWindow", "Untested")};
    for (int i = 0; i < filters.size(); ++i) {
        auto *action = menu->addAction(filters[i]);
        action->setCheckable(true);
        action->setChecked(i == 0);
        group->addAction(action);
        connect(action, &QAction::triggered, this, [this, i] {
            m_filterIndex = i;
            paintIcons();
            emit filterPicked(i);
        });
    }
    connect(m_filter, &QToolButton::clicked, this, [this, menu] { menu->popup(m_filter->mapToGlobal(QPoint(0, m_filter->height() + 6))); });
    connect(m_select, &QToolButton::clicked, this, &HomeToolbar::selectAllClicked);
    connect(m_sort, &QToolButton::clicked, this, &HomeToolbar::sortClicked);
    connect(m_test, &QToolButton::clicked, this, &HomeToolbar::testClicked);
    connect(m_auto, &QToolButton::clicked, this, &HomeToolbar::autoClicked);
    connect(m_view, &QToolButton::clicked, this, [this] { emit viewPicked((m_viewIndex + 1) % 3); });
    connect(themeManager(), &ThemeManager::themeChanged, this, [this] { paintIcons(); });
    setView(0);
}

void HomeToolbar::setView(int view) {
    m_viewIndex = qBound(0, view, 2);
    const QStringList names{QCoreApplication::translate("MainWindow", "List"), QCoreApplication::translate("MainWindow", "Cards"),
                            QCoreApplication::translate("MainWindow", "Table")};
    const QString tip = QCoreApplication::translate("MainWindow", "View: %1. Click for %2").arg(names[m_viewIndex], names[(m_viewIndex + 1) % 3]);
    m_view->setToolTip(tip);
    m_view->setAccessibleName(tip);
    paintIcons();
}

void HomeToolbar::setAllSelected(bool all) {
    m_select->setChecked(all);
    const QString tip = all ? QCoreApplication::translate("MainWindow", "Deselect all") : QCoreApplication::translate("MainWindow", "Select all");
    m_select->setToolTip(tip);
    m_select->setAccessibleName(tip);
    paintIcons();
}

void HomeToolbar::paintIcons() {
    const auto c = ShellColors::from(qApp->palette());
    const auto paint = [&c](QToolButton *button, const QString &name, const QColor &color) {
        button->setIcon(Lucide::icon(name, color, color, 18));
    };
    static const QStringList views{QStringLiteral("list"), QStringLiteral("layout-grid"), QStringLiteral("table")};
    paint(m_filter, QStringLiteral("list-filter"), m_filterIndex ? c.accent : c.text);
    paint(m_select, QStringLiteral("list-checks"), m_select->isChecked() ? c.accent : c.text);
    paint(m_sort, QStringLiteral("arrow-up-narrow-wide"), c.text);
    paint(m_test, QStringLiteral("zap"), c.text);
    paint(m_view, views[m_viewIndex], c.text);
    paint(m_auto, QStringLiteral("wand-sparkles"), onAccent(c.accent));
    m_search->findChild<QAction *>(QStringLiteral("magnifier"))->setIcon(Lucide::icon(QStringLiteral("search"), c.muted, c.muted, 16));
}

void HomeToolbar::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    const auto style = width() < kCompactBelow ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon;
    if (m_auto->toolButtonStyle() != style) m_auto->setToolButtonStyle(style);
}

SelectionBar::SelectionBar(QWidget *parent) : QFrame(parent) {
    setObjectName(QStringLiteral("selectionBar"));
    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(12, 3, 4, 3);
    row->setSpacing(1);
    m_count = new QLabel(this);
    m_count->setObjectName(QStringLiteral("selectionCount"));
    row->addWidget(m_count);
    row->addSpacing(8);

    const auto button = [this, row](const QString &icon, const QString &text, bool danger) {
        auto *b = toolButton(this, text);
        b->setFixedSize(28, 28);
        b->setIconSize(QSize(16, 16));
        const auto paint = [b, icon, danger] {
            const auto color = danger ? themeManager()->tokens.danger : ShellColors::from(qApp->palette()).text;
            b->setIcon(Lucide::icon(icon, color, color, 16));
        };
        paint();
        connect(themeManager(), &ThemeManager::themeChanged, b, paint);
        row->addWidget(b);
        return b;
    };
    const auto above = [](const QWidget *w) { return w->mapToGlobal(QPoint(0, 0)); };

    connect(button(QStringLiteral("zap"), QCoreApplication::translate("MainWindow", "Test latency"), false), &QToolButton::clicked,
            this, &SelectionBar::testClicked);
    connect(button(QStringLiteral("link"), QCoreApplication::translate("MainWindow", "Copy URL"), false), &QToolButton::clicked, this,
            &SelectionBar::copyClicked);
    auto *move = button(QStringLiteral("folders"), QCoreApplication::translate("MainWindow", "Move to group"), false);
    connect(move, &QToolButton::clicked, this, [this, move, above] { emit moveClicked(above(move)); });
    connect(button(QStringLiteral("trash-2"), QCoreApplication::translate("MainWindow", "Delete"), true), &QToolButton::clicked, this,
            &SelectionBar::deleteClicked);
    auto *more = button(QStringLiteral("ellipsis"), QCoreApplication::translate("MainWindow", "More"), false);
    connect(more, &QToolButton::clicked, this, [this, more, above] { emit moreClicked(above(more)); });
    connect(button(QStringLiteral("x"), QCoreApplication::translate("MainWindow", "Clear selection"), false), &QToolButton::clicked,
            this, &SelectionBar::clearClicked);
    parent->installEventFilter(this);
    hide();
}

void SelectionBar::setCount(int count) {
    m_count->setText(QCoreApplication::translate("MainWindow", "%1 selected").arg(count));
    setVisible(count > 0);
    if (count > 0) place();
}

bool SelectionBar::eventFilter(QObject *watched, QEvent *event) {
    if (watched == parentWidget() && event->type() == QEvent::Resize) place();
    return QFrame::eventFilter(watched, event);
}

void SelectionBar::place() {
    adjustSize();
    move((parentWidget()->width() - width()) / 2, parentWidget()->height() - height() - 16);
    raise();
}
