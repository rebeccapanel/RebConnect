#pragma once

#include <QHash>
#include <QItemSelection>
#include <QList>
#include <QModelIndex>
#include <QWidget>

class ServerListModel;
class ServerListView;

// Home's Cards and Table views. It draws the server list's model and works on that view's selection and open groups, so
// every action reads the same state in all three views. Sized to its content; the page around it scrolls.
class ProfileBoard : public QWidget {
    Q_OBJECT
public:
    enum class Mode { Cards, Table };
    ProfileBoard(ServerListView *list, ServerListModel *model, QWidget *parent = nullptr);

    void setMode(Mode mode);
    // Selects every profile of one group (the current one, else the first open one), or none when all already are.
    void selectAll();
    bool allSelected() const;
    // Whether the selection was made on purpose (a check box, Ctrl/Shift, select all). A plain click only marks a row.
    bool picking() const { return m_picking; }
    // The profiles the filter leaves, collapsed groups included.
    QList<int> shownIds() const;
    QList<int> selectedIds() const;

signals:
    // An invalid index is a click on nothing.
    void menuRequested(const QModelIndex &index, const QPoint &globalPos);
    void sortRequested(int gid, bool byLatency);
    void pickingChanged();

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    bool event(QEvent *event) override;

private:
    enum class Kind { Group, TableHeader, Profile };
    // A click target inside an item.
    enum class Part { Body, Check, More, Test, Update, Info, RowTest, SortName, SortLatency };
    struct Item {
        Kind kind;
        QRect rect;
        int group = 0; // row in the model
        int row = -1;  // row in the group
    };
    // Table columns, in logical (left-to-right) coordinates; width 0 = dropped on a narrow window.
    struct Columns {
        QRect check, name, type, latency, status, test, more;
    };

    // Every profile of the group selectAll() works on.
    QItemSelection oneGroup() const;
    QItemSelection wholeGroup(int group) const;
    bool isSelected(const QItemSelection &selection) const;
    void toggleGroup(const QItemSelection &selection);
    void setPicking(bool picking);
    void invalidate();
    void ensureLayout() const;
    QModelIndex indexOf(const Item &item) const;
    int itemAt(const QPoint &pos) const;
    Part partAt(const Item &item, const QPoint &pos) const;
    QRect partRect(const Item &item, Part part) const; // logical
    QRect latencyRect(const Item &item) const;         // logical
    Columns columns(const QRect &row) const;
    QRect visual(const QRect &logical) const;
    bool isRunning(const QModelIndex &index) const;
    void click(const QModelIndex &index, Qt::KeyboardModifiers modifiers);

    // An icon button, a little larger and in full text colour under the pointer, as in the list.
    void paintButton(QPainter &p, const Item &item, Part part, const QString &icon, const QColor &idle) const;
    void paintGroup(QPainter &p, const Item &item) const;
    void paintHeader(QPainter &p, const Item &item) const;
    void paintCard(QPainter &p, const Item &item) const;
    void paintRow(QPainter &p, const Item &item) const;

    ServerListView *m_list;
    ServerListModel *m_model;
    Mode m_mode = Mode::Cards;
    bool m_picking = false;
    mutable QList<Item> m_items;
    mutable bool m_dirty = true;
    bool m_queued = false;
    int m_hover = -1;
    Part m_hoverPart = Part::Body;
    // Where a shift-click range starts.
    QPersistentModelIndex m_anchor;
};
