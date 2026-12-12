#pragma once

#include <QList>
#include <QRectF>
#include <QString>
#include <QWidget>

// The snap-layout picker: a row of layouts, each a miniature display cut
// into zones. Pick a zone (click, or arrows and Enter) and the focused frame
// goes there; then the frames left on the workspace are offered, one zone at
// a time, to fill the rest. Esc finishes at any point; G puts the last snap
// group back together instead.
class SnapView : public QWidget {
    Q_OBJECT

public:
    struct Layout {
        QString name;
        QList<QRectF> zones; // fractions of the display
    };
    struct Frame {
        QString address, appClass, title;
        bool focused = false;
    };

    explicit SnapView(QWidget *parent = nullptr);
    void setLayouts(const QList<Layout> &layouts);
    void setFrames(const QList<Frame> &frames);
    // Where the keyboard is: a layout and a zone in it, or (while filling) a frame.
    int layoutIndex() const { return m_layout; }
    int zoneIndex() const { return m_zone; }
    bool isFilling() const { return m_filling >= 0; }
    int fillingZone() const { return m_filling; }
    QSize sizeHint() const override;

    // The rectangle a layout's miniature is drawn in.
    QRectF miniRect(int layout) const;
    QRectF zoneRect(int layout, int zone) const;
    QRectF frameRowRect(int row) const;

signals:
    // Put a frame (the focused one when address is empty) in a layout's zone.
    void put(const QString &layout, int zone, const QString &address);
    void finished();
    // G: put the last snap group back together instead.
    void restoreGroup();

protected:
    void paintEvent(QPaintEvent *) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    void pick(int layout, int zone);
    void fill(int row);
    void nextToFill();
    QList<Frame> waiting() const;

    QList<Layout> m_layouts;
    QList<Frame> m_frames;
    QStringList m_placed;
    QList<int> m_filled;
    int m_layout = 0, m_zone = 0;
    int m_filling = -1, m_row = 0;
};
