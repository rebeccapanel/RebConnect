#include "include/ui/utils/ProfileBoard.h"

#include <QGuiApplication>
#include <QApplication>
#include <QContextMenuEvent>
#include <QItemSelectionModel>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QTimer>
#include <QToolTip>

#include "include/database/ProfilesRepo.h"
#include "include/database/entities/Profile.h"
#include "include/engine/Lifecycle.h"
#include "include/global/Configs.hpp"
#include "include/ui/setting/ThemeManager.hpp"
#include "include/ui/utils/LucideIcon.h"
#include "include/ui/utils/ServerListView.h"
#include "include/ui/utils/ShellColors.h"

namespace {
    constexpr int kBoardGroupHeight = 56;
    constexpr int kBoardGap = 8;
    constexpr int kBoardCardHeight = 82;
    constexpr int kBoardCardMinWidth = 250;
    constexpr int kBoardCardMaxWidth = 320;
    constexpr int kBoardHeaderHeight = 34;
    constexpr int kBoardRowHeight = 58;

    struct BoardColors {
        QColor card, header, text, muted, line, accent, success, warning, danger, selected, hover;
    };

    BoardColors boardColors() {
        const auto sc = ShellColors::from(qApp->palette());
        const auto &tokens = themeManager()->tokens;
        const QColor accent = tokens.accent.isValid() ? tokens.accent : sc.accent;
        return {ShellColors::mix(sc.window, sc.text, 0.03),
                sc.surface,
                sc.text,
                ShellColors::mix(sc.window, sc.text, 0.66),
                ShellColors::mix(sc.surface, sc.text, 0.12),
                accent,
                tokens.success,
                tokens.warning,
                tokens.danger,
                ShellColors::mix(sc.surface, accent, sc.dark ? 0.22 : 0.14),
                ShellColors::mix(sc.surface, sc.text, sc.dark ? 0.05 : 0.04)};
    }

    QColor boardLatencyColor(int kind, const BoardColors &c) {
        switch (kind) {
        case 1: return c.success;
        case 2: return c.warning;
        case 3: return c.danger;
        case 4: return c.accent;
        default: return c.muted;
        }
    }

    QFont boardFont(const QFont &base, int pixels, bool bold = false) {
        QFont font = base;
        font.setPixelSize(pixels);
        if (bold) font.setWeight(QFont::DemiBold);
        return font;
    }

    void boardBox(QPainter &p, const QRect &r, const QColor &fill, const QColor &border, qreal radius = 8) {
        p.setPen(QPen(border, 1));
        p.setBrush(fill);
        p.drawRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
    }

    void boardIcon(QPainter &p, const QString &name, const QRect &r, const QColor &color, int size = 16) {
        const qreal dpr = p.device() != nullptr ? p.device()->devicePixelRatioF() : 1.0;
        p.drawPixmap(r.center().x() - size / 2 + 1, r.center().y() - size / 2 + 1, Lucide::pixmap(name, color, size, dpr));
    }

    void boardCheck(QPainter &p, const QRect &r, bool checked, const BoardColors &c) {
        QColor edge = c.muted;
        edge.setAlpha(120);
        boardBox(p, r, checked ? c.accent : Qt::transparent, checked ? c.accent : edge, 4);
        if (checked) boardIcon(p, QStringLiteral("check"), r, Qt::white, 10);
    }

    void boardFlag(QPainter &p, const QRect &r, const QString &code, const BoardColors &c) {
        const qreal dpr = p.device() != nullptr ? p.device()->devicePixelRatioF() : 1.0;
        const QPixmap flag = code.isEmpty() ? QPixmap() : ServerItemDelegate::flagPixmap(code, r.width(), dpr);
        if (!flag.isNull()) {
            p.drawPixmap(r.topLeft(), flag);
            return;
        }
        p.setPen(Qt::NoPen);
        p.setBrush(c.accent);
        p.drawEllipse(r);
    }
    QColor boardTint(QColor color, int alpha) {
        color.setAlpha(alpha);
        return color;
    }

    // A panel that is square where it joins its neighbour.
    void boardPanel(QPainter &p, const QRect &r, const QColor &fill, const QColor &border, bool roundTop, bool roundBottom) {
        p.save();
        p.setClipRect(r);
        boardBox(p, r.adjusted(0, roundTop ? 0 : -12, 0, roundBottom ? 0 : 12), fill, border, 10);
        p.restore();
    }

    // A rounded label centred on the row, starting at `left` of the logical rect.
    QRect boardPill(const QRect &cell, int textWidth, int extra = 0) {
        return QRect(cell.left() + 8, cell.center().y() - 11, qMin(textWidth + 20 + extra, cell.width() - 12), 23);
    }
} // namespace

ProfileBoard::ProfileBoard(ServerListView *list, ServerListModel *model, QWidget *parent)
    : QWidget(parent), m_list(list), m_model(model) {
    setMouseTracking(true);
    setFocusPolicy(Qt::ClickFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    connect(model, &QAbstractItemModel::modelReset, this, &ProfileBoard::invalidate);
    connect(model, &QAbstractItemModel::rowsInserted, this, &ProfileBoard::invalidate);
    connect(model, &QAbstractItemModel::rowsRemoved, this, &ProfileBoard::invalidate);
    connect(model, &QAbstractItemModel::layoutChanged, this, &ProfileBoard::invalidate);
    connect(model, &QAbstractItemModel::dataChanged, this, [this] { update(); });
    connect(list, &QTreeView::expanded, this, &ProfileBoard::invalidate);
    connect(list, &QTreeView::collapsed, this, &ProfileBoard::invalidate);
    connect(list->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        const auto picked = selectedIds().size();
        if (picked == 0) setPicking(false);
        else if (picked > 1 || QGuiApplication::keyboardModifiers() & (Qt::ControlModifier | Qt::ShiftModifier)) setPicking(true);
        update();
    });
    // A plain click in the list starts over.
    connect(list, &QAbstractItemView::pressed, this, [this] {
        if (QGuiApplication::mouseButtons() == Qt::LeftButton &&
            !(QGuiApplication::keyboardModifiers() & (Qt::ControlModifier | Qt::ShiftModifier)))
            setPicking(false);
    });
    connect(themeManager(), &ThemeManager::themeChanged, this, [this] { update(); });
}

void ProfileBoard::setMode(Mode mode) {
    if (mode == m_mode) return;
    m_mode = mode;
    invalidate();
}

void ProfileBoard::invalidate() {
    m_dirty = true;
    m_hover = -1;
    if (m_queued) return;
    m_queued = true;
    // A reset is followed by the groups being opened again; lay out once, after that.
    QTimer::singleShot(0, this, [this] {
        m_queued = false;
        ensureLayout();
        const int height = m_items.isEmpty() ? 0 : m_items.last().rect.bottom() + 1 + kBoardGap;
        setFixedHeight(height);
        update();
    });
}

void ProfileBoard::ensureLayout() const {
    if (!m_dirty) return;
    m_dirty = false;
    m_items.clear();
    const int w = qMax(width(), 320);
    const int perRow = qMax(1, (w + kBoardGap) / (kBoardCardMinWidth + kBoardGap));
    const int cardWidth = qMin(kBoardCardMaxWidth, (w - kBoardGap * (perRow - 1)) / perRow);
    int y = 0;
    for (int g = 0; g < m_model->rowCount(); ++g) {
        const QModelIndex group = m_model->index(g, 0);
        m_items.append({Kind::Group, QRect(0, y, w, kBoardGroupHeight), g, -1});
        y += kBoardGroupHeight;
        const int count = m_model->rowCount(group);
        if (!m_list->isExpanded(group) || count == 0) {
            y += kBoardGap;
            continue;
        }
        if (m_mode == Mode::Cards) y += kBoardGap;
        if (m_mode == Mode::Cards) {
            for (int i = 0; i < count; ++i) {
                const QRect r((i % perRow) * (cardWidth + kBoardGap), y + (i / perRow) * (kBoardCardHeight + kBoardGap), cardWidth,
                              kBoardCardHeight);
                m_items.append({Kind::Profile, r, g, i});
            }
            y += ((count + perRow - 1) / perRow) * (kBoardCardHeight + kBoardGap);
        } else {
            m_items.append({Kind::TableHeader, QRect(0, y, w, kBoardHeaderHeight), g, -1});
            y += kBoardHeaderHeight;
            for (int i = 0; i < count; ++i, y += kBoardRowHeight) {
                m_items.append({Kind::Profile, QRect(0, y, w, kBoardRowHeight), g, i});
            }
            y += kBoardGap + 4;
        }
    }
}

QModelIndex ProfileBoard::indexOf(const Item &item) const {
    const QModelIndex group = m_model->index(item.group, 0);
    return item.kind == Kind::Profile ? m_model->index(item.row, 0, group) : group;
}

QRect ProfileBoard::visual(const QRect &logical) const {
    return QStyle::visualRect(layoutDirection(), rect(), logical);
}

int ProfileBoard::itemAt(const QPoint &pos) const {
    ensureLayout();
    const QPoint logical = QStyle::visualPos(layoutDirection(), rect(), pos);
    for (int i = 0; i < m_items.size(); ++i) {
        if (m_items[i].rect.contains(logical)) return i;
    }
    return -1;
}

ProfileBoard::Columns ProfileBoard::columns(const QRect &row) const {
    Columns c;
    c.check = QRect(row.left(), row.top(), 48, row.height());
    c.more = QRect(row.right() - 43, row.top(), 36, row.height());
    c.test = c.more.translated(-36, 0);
    const int left = c.check.right() + 1;
    const int space = c.test.left() - left;
    const bool wide = row.width() >= 640;
    const int latency = qBound(96, space * 15 / 100, 160);
    const int type = wide ? space * 23 / 100 : 0;
    const int status = wide ? space * 14 / 100 : 0;
    int x = left;
    const auto next = [&](int width) {
        const QRect r(x, row.top(), width, row.height());
        x += width;
        return r;
    };
    c.name = next(space - latency - type - status);
    c.type = next(type);
    c.latency = next(latency);
    c.status = next(status);
    return c;
}

QRect ProfileBoard::latencyRect(const Item &item) const {
    const QRect &r = item.rect;
    if (m_mode == Mode::Table) return columns(r).latency;
    const QString text = indexOf(item).data(ServerListModel::LatencyTextRole).toString();
    const int w = text.isEmpty() ? 0 : QFontMetrics(boardFont(font(), 12)).horizontalAdvance(text) + 8;
    return QRect(r.right() - 38 - w, r.bottom() - 31, w, 24);
}

QRect ProfileBoard::partRect(const Item &item, Part part) const {
    const QRect &r = item.rect;
    if (item.kind == Kind::Group) {
        const bool subscription = indexOf(item).data(ServerListModel::IsSubscriptionRole).toBool();
        const QRect test(r.right() - 38, r.center().y() - 12, 24, 24);
        const QRect info(test.left() - 30, test.top(), 24, 24);
        if (part == Part::Test) return test;
        if (part == Part::Info) return info;
        if (part == Part::Update && subscription) return info.translated(-30, 0);
        return {};
    }
    if (item.kind == Kind::TableHeader) {
        if (part == Part::Check) return QRect(r.left() + 19, r.center().y() - 7, 14, 14);
        if (part == Part::SortName) return columns(r).name;
        if (part == Part::SortLatency) return columns(r).latency;
        return {};
    }
    const bool table = m_mode == Mode::Table;
    if (part == Part::Check) return QRect(r.left() + (table ? 19 : 15), r.center().y() - 7, 14, 14);
    if (part == Part::More) return table ? QRect(columns(r).more.left() + 6, r.center().y() - 12, 24, 24)
                                         : QRect(r.right() - 32, r.top() + 8, 24, 24);
    if (part == Part::RowTest) return table ? QRect(columns(r).test.left() + 6, r.center().y() - 12, 24, 24)
                                            : QRect(r.right() - 32, r.bottom() - 31, 24, 24);
    return {};
}

ProfileBoard::Part ProfileBoard::partAt(const Item &item, const QPoint &pos) const {
    const QPoint logical = QStyle::visualPos(layoutDirection(), rect(), pos);
    for (const Part part : {Part::Check, Part::More, Part::Test, Part::Update, Part::Info, Part::RowTest, Part::SortName, Part::SortLatency}) {
        // A check box is small; a few pixels around it count too.
        const int slack = part == Part::Check ? 6 : 0;
        const QRect r = partRect(item, part);
        if (!r.isNull() && r.adjusted(-slack, -slack, slack, slack).contains(logical)) return part;
    }
    return Part::Body;
}

bool ProfileBoard::isRunning(const QModelIndex &index) const {
    const int connected = Engine::Lifecycle::RunningProfileId();
    return connected != Configs::NoProfileId && index.data(ServerListModel::ProfileIdRole).toInt() == connected;
}

void ProfileBoard::paintEvent(QPaintEvent *event) {
    ensureLayout();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    // Only what is on screen: a subscription can hold thousands of profiles.
    const QRect dirty = event->rect();
    for (const Item &item : std::as_const(m_items)) {
        const QRect shown = visual(item.rect);
        if (shown.bottom() < dirty.top()) continue;
        if (shown.top() > dirty.bottom()) break;
        switch (item.kind) {
        case Kind::Group: paintGroup(p, item); break;
        case Kind::TableHeader: paintHeader(p, item); break;
        case Kind::Profile:
            if (m_mode == Mode::Cards) paintCard(p, item);
            else paintRow(p, item);
            break;
        }
    }
}

void ProfileBoard::paintButton(QPainter &p, const Item &item, Part part, const QString &icon, const QColor &idle) const {
    const QRect r = partRect(item, part);
    if (r.isNull()) return;
    const bool hot = m_hover >= 0 && m_hover < m_items.size() && &m_items[m_hover] == &item && m_hoverPart == part;
    boardIcon(p, icon, visual(r), hot ? boardColors().text : idle, hot ? 18 : 15);
}

void ProfileBoard::paintGroup(QPainter &p, const Item &item) const {
    const BoardColors c = boardColors();
    const QModelIndex index = indexOf(item);
    const bool hovered = m_hover >= 0 && m_hover < m_items.size() && &m_items[m_hover] == &item;
    const bool rtl = layoutDirection() == Qt::RightToLeft;
    const bool open = m_list->isExpanded(index);
    const int align = QStyle::visualAlignment(layoutDirection(), Qt::AlignLeft | Qt::AlignVCenter);
    const QRect r = item.rect;
    // In the table an open group and its rows are one card.
    const bool joined = m_mode == Mode::Table && open && m_model->rowCount(index) > 0;
    boardPanel(p, visual(r), hovered ? c.hover : c.header, c.line, true, !joined);
    boardIcon(p, open ? QStringLiteral("chevron-down") : rtl ? QStringLiteral("chevron-left") : QStringLiteral("chevron-right"),
              visual(QRect(r.left() + 14, r.center().y() - 10, 20, 20)), c.muted);

    const QRect update = partRect(item, Part::Update);
    const QRect info = partRect(item, Part::Info);
    const int textWidth = (update.isNull() ? info : update).left() - r.left() - 56;
    const QFont bold = boardFont(font(), 13, true);
    p.setFont(bold);
    p.setPen(index.data(ServerListModel::ExpiredRole).toBool() ? c.danger : c.text);
    p.drawText(visual(QRect(r.left() + 46, r.top() + 9, textWidth, 20)), align,
               QFontMetrics(bold).elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight, textWidth));
    const QFont small = boardFont(font(), 11);
    p.setFont(small);
    p.setPen(c.muted);
    p.drawText(visual(QRect(r.left() + 46, r.top() + 29, textWidth, 18)), align,
               QFontMetrics(small).elidedText(index.data(ServerListModel::SubtitleRole).toString(), Qt::ElideRight, textWidth));

    paintButton(p, item, Part::Update, QStringLiteral("refresh-cw"), c.muted);
    paintButton(p, item, Part::Info, QStringLiteral("info"),
                index.data(ServerListModel::AnnouncementUnseenRole).toBool() ? c.accent : c.muted);
    paintButton(p, item, Part::Test, QStringLiteral("zap"), c.muted);
}

void ProfileBoard::paintHeader(QPainter &p, const Item &item) const {
    const BoardColors c = boardColors();
    const Columns col = columns(item.rect);
    const int align = QStyle::visualAlignment(layoutDirection(), Qt::AlignLeft | Qt::AlignVCenter);
    boardPanel(p, visual(item.rect), c.card, c.line, false, false);
    p.setFont(boardFont(font(), 11, true));
    p.setPen(boardTint(c.muted, 190));
    const auto title = [&](const QRect &r, const QString &text) {
        if (r.width() > 0) p.drawText(visual(r.adjusted(8, 0, 0, 0)), align, text);
    };
    const QItemSelection group = wholeGroup(item.group);
    boardCheck(p, visual(partRect(item, Part::Check)), m_picking && isSelected(group), c);
    title(col.name, tr("Name"));
    title(col.type, tr("Protocol"));
    title(col.latency, tr("Latency"));
    title(col.status, tr("Status"));
}

void ProfileBoard::paintCard(QPainter &p, const Item &item) const {
    const BoardColors c = boardColors();
    const QModelIndex index = indexOf(item);
    const bool marked = m_list->selectionModel()->isSelected(index);
    const bool selected = m_picking && marked;
    const bool running = isRunning(index);
    const bool hovered = m_hover >= 0 && m_hover < m_items.size() && &m_items[m_hover] == &item;
    const int align = QStyle::visualAlignment(layoutDirection(), Qt::AlignLeft | Qt::AlignVCenter);
    const QRect r = item.rect;
    boardBox(p, visual(r), selected || running ? c.selected : hovered || marked ? c.hover : c.header, selected || running ? c.accent : c.line, 10);

    boardCheck(p, visual(partRect(item, Part::Check)), selected, c);
    boardFlag(p, visual(QRect(r.left() + 42, r.center().y() - 12, 24, 24)), index.data(ServerListModel::FlagRole).toString(), c);

    const QRect latency = latencyRect(item);
    const int textLeft = r.left() + 76;
    const int textWidth = r.right() - 36 - textLeft;
    const QFont bold = boardFont(font(), 13, true);
    const QFontMetrics metrics(bold);
    p.setFont(bold);
    p.setPen(c.text);
    p.drawText(visual(QRect(textLeft, r.top() + 16, textWidth, 20)), align,
               metrics.elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight, textWidth));
    QString subtitle = index.data(ServerListModel::SubtitleRole).toString();
    if (running) subtitle += QStringLiteral(" · ") + tr("Running");
    const QFont small = boardFont(font(), 11);
    const int subtitleWidth = latency.left() - textLeft - 4;
    p.setFont(small);
    p.setPen(c.muted);
    p.drawText(visual(QRect(textLeft, r.top() + 46, subtitleWidth, 18)), align,
               QFontMetrics(small).elidedText(subtitle, Qt::ElideRight, subtitleWidth));

    p.setFont(boardFont(font(), 12));
    p.setPen(boardLatencyColor(index.data(ServerListModel::LatencyKindRole).toInt(), c));
    p.drawText(visual(latency), Qt::AlignCenter, index.data(ServerListModel::LatencyTextRole).toString());
    paintButton(p, item, Part::More, QStringLiteral("ellipsis"), c.muted);
    paintButton(p, item, Part::RowTest, QStringLiteral("zap"), c.muted);
}

void ProfileBoard::paintRow(QPainter &p, const Item &item) const {
    const BoardColors c = boardColors();
    const QModelIndex index = indexOf(item);
    const bool marked = m_list->selectionModel()->isSelected(index);
    const bool selected = m_picking && marked;
    const bool running = isRunning(index);
    const bool hovered = m_hover >= 0 && m_hover < m_items.size() && &m_items[m_hover] == &item;
    const bool last = item.row == m_model->rowCount(index.parent()) - 1;
    const int align = QStyle::visualAlignment(layoutDirection(), Qt::AlignLeft | Qt::AlignVCenter);
    const QRect r = item.rect;
    const Columns col = columns(r);
    boardPanel(p, visual(r), c.card, c.line, false, last);
    // The hover and selection wash floats inside the card.
    if (marked || hovered) {
        p.setPen(Qt::NoPen);
        p.setBrush(selected ? c.selected : c.hover);
        p.drawRoundedRect(visual(r.adjusted(6, 3, -6, -3)), 8, 8);
    } else if (item.row > 0) {
        p.setPen(QPen(boardTint(c.line, 130), 1));
        const QRect line = visual(r.adjusted(16, 0, -16, 0));
        p.drawLine(line.topLeft(), line.topRight());
    }
    if (running) {
        p.setPen(Qt::NoPen);
        p.setBrush(c.success);
        p.drawRoundedRect(visual(QRect(r.left() + 7, r.center().y() - 11, 3, 22)), 1.5, 1.5);
    }

    boardCheck(p, visual(partRect(item, Part::Check)), selected, c);
    boardFlag(p, visual(QRect(col.name.left() + 8, r.center().y() - 13, 26, 26)), index.data(ServerListModel::FlagRole).toString(), c);

    // Name over address.
    const int textLeft = col.name.left() + 44;
    const int textWidth = col.name.right() - textLeft - 4;
    const QFont bold = boardFont(font(), 13, true);
    p.setFont(bold);
    p.setPen(c.text);
    p.drawText(visual(QRect(textLeft, r.top() + 10, textWidth, 20)), align,
               QFontMetrics(bold).elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight, textWidth));
    const QFont small = boardFont(font(), 11);
    p.setFont(small);
    p.setPen(c.muted);
    p.drawText(visual(QRect(textLeft, r.top() + 30, textWidth, 18)), align | Qt::TextForceLeftToRight,
               QFontMetrics(small).elidedText(index.data(ServerListModel::AddressRole).toString(), Qt::ElideMiddle, textWidth));

    const QFontMetrics metrics(small);
    const auto pill = [&](const QRect &box, const QColor &fill, const QColor &ink, const QString &text, bool dot) {
        p.setPen(Qt::NoPen);
        p.setBrush(fill);
        p.drawRoundedRect(visual(box), 11.5, 11.5);
        if (dot) {
            p.setBrush(ink);
            p.drawEllipse(visual(QRect(box.left() + 9, box.center().y() - 2, 6, 6)));
        }
        p.setPen(ink);
        const int room = box.width() - (dot ? 26 : 12);
        p.drawText(visual(box.adjusted(dot ? 20 : 6, 0, -6, 0)), Qt::AlignCenter, metrics.elidedText(text, Qt::ElideRight, room));
    };
    if (col.type.width() > 0) {
        const QString type = index.data(ServerListModel::SubtitleRole).toString();
        pill(boardPill(col.type, metrics.horizontalAdvance(type)), boardTint(c.text, 16), c.muted, type, false);
    }
    const QString latency = index.data(ServerListModel::LatencyTextRole).toString();
    if (latency.isEmpty()) {
        p.setPen(c.muted);
        p.drawText(visual(col.latency.adjusted(18, 0, 0, 0)), align, QStringLiteral("—"));
    } else {
        const QColor ink = boardLatencyColor(index.data(ServerListModel::LatencyKindRole).toInt(), c);
        pill(boardPill(col.latency, metrics.horizontalAdvance(latency)), boardTint(ink, 32), ink, latency, false);
    }
    if (col.status.width() > 0) {
        if (running) {
            const QString text = tr("Running");
            pill(boardPill(col.status, metrics.horizontalAdvance(text), 14), boardTint(c.success, 36), c.success, text, true);
        } else {
            p.setPen(boardTint(c.muted, 140));
            p.drawText(visual(col.status.adjusted(18, 0, 0, 0)), align, QStringLiteral("—"));
        }
    }
    paintButton(p, item, Part::RowTest, QStringLiteral("zap"), c.muted);
    paintButton(p, item, Part::More, QStringLiteral("ellipsis"), c.muted);
}

void ProfileBoard::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    if (event->oldSize().width() != event->size().width()) invalidate();
}

void ProfileBoard::showEvent(QShowEvent *event) {
    invalidate();
    QWidget::showEvent(event);
}

QItemSelection ProfileBoard::oneGroup() const {
    // One group at a time, as the actions work: the one holding the current row or the selection, else the first open one.
    const auto *selection = m_list->selectionModel();
    QModelIndex current = selection->currentIndex();
    if (!selection->isSelected(current)) current = selection->selectedIndexes().value(0);
    int group = current.isValid() ? (ServerListModel::isGroup(current) ? current.row() : current.parent().row()) : -1;
    const auto usable = [this](int g) {
        const QModelIndex index = m_model->index(g, 0);
        return m_list->isExpanded(index) && m_model->rowCount(index) > 0;
    };
    if (group < 0 || !usable(group)) {
        group = -1;
        for (int g = 0; g < m_model->rowCount() && group < 0; ++g) {
            if (usable(g)) group = g;
        }
    }
    if (group < 0) return {};
    return wholeGroup(group);
}

QItemSelection ProfileBoard::wholeGroup(int group) const {
    const QModelIndex parent = m_model->index(group, 0);
    if (m_model->rowCount(parent) == 0) return {};
    return {m_model->index(0, 0, parent), m_model->index(m_model->rowCount(parent) - 1, 0, parent)};
}

bool ProfileBoard::isSelected(const QItemSelection &selection) const {
    const auto indexes = selection.indexes();
    return !indexes.isEmpty() && std::ranges::all_of(indexes, [this](const QModelIndex &index) {
        return m_list->selectionModel()->isSelected(index);
    });
}

bool ProfileBoard::allSelected() const {
    return isSelected(oneGroup());
}

void ProfileBoard::toggleGroup(const QItemSelection &selection) {
    if (m_picking && isSelected(selection)) {
        m_list->selectionModel()->clearSelection();
        return;
    }
    setPicking(true);
    m_list->selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
}

void ProfileBoard::selectAll() {
    toggleGroup(oneGroup());
}

void ProfileBoard::setPicking(bool picking) {
    if (m_picking == picking) return;
    m_picking = picking;
    update();
    emit pickingChanged();
}

QList<int> ProfileBoard::shownIds() const {
    QList<int> ids;
    for (int g = 0; g < m_model->rowCount(); ++g) {
        const QModelIndex group = m_model->index(g, 0);
        for (int i = 0; i < m_model->rowCount(group); ++i)
            ids << m_model->index(i, 0, group).data(ServerListModel::ProfileIdRole).toInt();
    }
    return ids;
}

QList<int> ProfileBoard::selectedIds() const {
    QList<int> ids;
    for (const QModelIndex &index : m_list->selectionModel()->selectedIndexes()) {
        if (!ServerListModel::isGroup(index)) ids << index.data(ServerListModel::ProfileIdRole).toInt();
    }
    return ids;
}

void ProfileBoard::click(const QModelIndex &index, Qt::KeyboardModifiers modifiers) {
    auto *selection = m_list->selectionModel();
    setPicking(modifiers & (Qt::ControlModifier | Qt::ShiftModifier));
    if (modifiers.testFlag(Qt::ShiftModifier) && m_anchor.isValid() && m_anchor.parent() == index.parent()) {
        const bool down = m_anchor.row() <= index.row();
        const QItemSelection range(down ? QModelIndex(m_anchor) : index, down ? index : QModelIndex(m_anchor));
        selection->select(range, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        selection->setCurrentIndex(index, QItemSelectionModel::NoUpdate);
        return;
    }
    m_anchor = index;
    selection->setCurrentIndex(index, (modifiers.testFlag(Qt::ControlModifier) ? QItemSelectionModel::Toggle
                                                                               : QItemSelectionModel::ClearAndSelect) |
                                          QItemSelectionModel::Rows);
}

void ProfileBoard::mousePressEvent(QMouseEvent *event) {
    const int i = itemAt(event->pos());
    if (i < 0 || event->button() != Qt::LeftButton) return;
    const Item item = m_items[i];
    const QModelIndex index = indexOf(item);
    const int gid = m_model->groupIdAt(index);
    const Part part = partAt(item, event->pos());
    switch (item.kind) {
    case Kind::Group:
        if (part == Part::Test) emit m_list->groupTestClicked(gid);
        else if (part == Part::Update) emit m_list->groupRefreshClicked(gid);
        else if (part == Part::Info) emit m_list->groupInfoClicked(gid);
        else {
            m_list->setExpanded(index, !m_list->isExpanded(index));
            emit m_list->groupToggled(gid, m_list->isExpanded(index));
        }
        return;
    case Kind::TableHeader:
        if (part == Part::Check) toggleGroup(wholeGroup(item.group));
        else if (part == Part::SortName) emit sortRequested(gid, false);
        else if (part == Part::SortLatency) emit sortRequested(gid, true);
        return;
    case Kind::Profile:
        break;
    }
    if (part == Part::RowTest) {
        // Testing a profile does not select it.
        emit m_list->profileTestClicked(gid, index.data(ServerListModel::ProfileIdRole).toInt());
    } else if (part == Part::Check) {
        m_anchor = index;
        // The first tick starts from nothing: a row only marked by a click is not part of it.
        if (!m_picking) m_list->selectionModel()->clearSelection();
        setPicking(true);
        m_list->selectionModel()->setCurrentIndex(index, QItemSelectionModel::Toggle | QItemSelectionModel::Rows);
    } else if (part == Part::More) {
        if (!m_list->selectionModel()->isSelected(index)) click(index, Qt::NoModifier);
        emit menuRequested(index, event->globalPosition().toPoint());
    } else {
        click(index, event->modifiers());
    }
}

void ProfileBoard::mouseDoubleClickEvent(QMouseEvent *event) {
    const int i = itemAt(event->pos());
    if (i < 0 || event->button() != Qt::LeftButton) return;
    const Item item = m_items[i];
    if (item.kind != Kind::Profile || partAt(item, event->pos()) != Part::Body) return;
    const QModelIndex index = indexOf(item);
    emit m_list->profileActivated(m_model->groupIdAt(index), index.data(ServerListModel::ProfileIdRole).toInt());
}

void ProfileBoard::mouseMoveEvent(QMouseEvent *event) {
    const int i = itemAt(event->pos());
    const Part part = i < 0 ? Part::Body : partAt(m_items[i], event->pos());
    const bool clickable = i >= 0 && (m_items[i].kind == Kind::Group || part != Part::Body);
    if (clickable) setCursor(Qt::PointingHandCursor);
    else unsetCursor();
    if (i == m_hover && part == m_hoverPart) return;
    m_hover = i;
    m_hoverPart = part;
    update();
}

void ProfileBoard::leaveEvent(QEvent *event) {
    m_hover = -1;
    update();
    QWidget::leaveEvent(event);
}

void ProfileBoard::keyPressEvent(QKeyEvent *event) {
    auto *selection = m_list->selectionModel();
    if (event->matches(QKeySequence::SelectAll)) {
        if (!(m_picking && allSelected())) selectAll();
        return;
    }
    const QModelIndex current = selection->currentIndex();
    const bool onProfile = current.isValid() && !ServerListModel::isGroup(current);
    if (onProfile && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) {
        emit m_list->profileActivated(m_model->groupIdAt(current), current.data(ServerListModel::ProfileIdRole).toInt());
        return;
    }
    const int step = event->key() == Qt::Key_Down || event->key() == Qt::Key_Right ? 1
                     : event->key() == Qt::Key_Up || event->key() == Qt::Key_Left ? -1
                                                                                  : 0;
    if (step == 0) {
        QWidget::keyPressEvent(event);
        return;
    }
    ensureLayout();
    int at = -1;
    for (int i = 0; i < m_items.size() && at < 0; ++i) {
        if (m_items[i].kind == Kind::Profile && indexOf(m_items[i]) == current) at = i;
    }
    for (int i = at < 0 ? 0 : at + step; i >= 0 && i < m_items.size(); i += at < 0 ? 1 : step) {
        if (m_items[i].kind != Kind::Profile) continue;
        click(indexOf(m_items[i]), event->modifiers() & Qt::ShiftModifier);
        for (auto *parent = parentWidget(); parent; parent = parent->parentWidget()) {
            auto *area = qobject_cast<QScrollArea *>(parent);
            if (!area || !area->widget()) continue;
            const QPoint center = mapTo(area->widget(), visual(m_items[i].rect).center());
            area->ensureVisible(center.x(), center.y(), 0, m_items[i].rect.height());
            break;
        }
        break;
    }
}

void ProfileBoard::contextMenuEvent(QContextMenuEvent *event) {
    const int i = itemAt(event->pos());
    const QModelIndex index = i < 0 || m_items[i].kind == Kind::TableHeader ? QModelIndex() : indexOf(m_items[i]);
    emit menuRequested(index, event->globalPos());
}

bool ProfileBoard::event(QEvent *event) {
    if (event->type() != QEvent::ToolTip) return QWidget::event(event);
    const auto *help = static_cast<QHelpEvent *>(event);
    const int i = itemAt(help->pos());
    if (i < 0 || m_items[i].kind != Kind::Profile) {
        QToolTip::hideText();
        return true;
    }
    const Item item = m_items[i];
    const QModelIndex index = indexOf(item);
    const QRect latency = visual(latencyRect(item));
    if (index.data(ServerListModel::LatencyKindRole).toInt() == 3 && latency.contains(help->pos())) {
        const auto profile = Configs::dataManager->profilesRepo->GetProfile(index.data(ServerListModel::ProfileIdRole).toInt());
        if (profile) {
            QToolTip::showText(help->globalPos(), profile->FailureToolTip(), this, latency);
            return true;
        }
    }
    QString tip = QStringLiteral("\u2066") + index.data(ServerListModel::AddressRole).toString() + QStringLiteral("\u2069");
    if (const QString exitIp = index.data(ServerListModel::ExitIpRole).toString(); !exitIp.isEmpty())
        tip += QLatin1Char('\n') + tr("Exit IP: %1").arg(exitIp);
    QToolTip::showText(help->globalPos(), tip, this, visual(item.rect));
    return true;
}
