#pragma once

#include <QFrame>

class QLineEdit;
class QToolButton;

// Home's toolbar: search, one capsule of icon buttons, and Auto connect as the single prominent action.
class HomeToolbar : public QWidget {
    Q_OBJECT
public:
    explicit HomeToolbar(QWidget *parent = nullptr);

    QLineEdit *search() const { return m_search; }
    // 0 list, 1 cards, 2 table; the one view button shows it.
    void setView(int view);
    void setAllSelected(bool all);

signals:
    void viewPicked(int view);
    void filterPicked(int filter);
    void selectAllClicked();
    void sortClicked();
    void testClicked();
    void autoClicked();

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    void paintIcons();

    QLineEdit *m_search;
    QToolButton *m_filter, *m_select, *m_sort, *m_test, *m_view, *m_auto;
    int m_viewIndex = 0;
    int m_filterIndex = 0;
};

// What can be done with the picked profiles: a small capsule floating over the bottom of its parent, hidden while
// nothing is picked.
class SelectionBar : public QFrame {
    Q_OBJECT
public:
    explicit SelectionBar(QWidget *parent);

    void setCount(int count);

signals:
    void testClicked();
    void copyClicked();
    void moveClicked(const QPoint &globalPos);
    void deleteClicked();
    void moreClicked(const QPoint &globalPos);
    void clearClicked();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void place();

private:
    class QLabel *m_count;
};
