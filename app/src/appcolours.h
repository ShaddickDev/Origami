#pragma once

#include <QLineEdit>

#include "tactile.h"

class OrigamiClient;
class Settings;

// The custom app colours: the ground, the text and the accent, each picked
// from the theme's own colours or typed as #rrggbb. The first swatch of a
// row is the theme's own, which is also what an empty setting means.
class AppColours : public Tactile {
    Q_OBJECT

public:
    AppColours(Settings *settings, OrigamiClient *client, QWidget *parent = nullptr);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return {360, 150}; }
    // The swatch `index` of row `row`, for tests and clicks; index 0 is the theme's own.
    QRectF swatchRect(int row, int index) const;
    QList<QColor> swatches() const;
    // How many swatches a row shows, the theme's own included.
    int shown() const;
    QLineEdit *field(int row) const { return m_fields.value(row); }
    static QStringList keys();
    // How far apart the text and the background are, as WCAG measures it.
    qreal contrast() const;

protected:
    void paintEvent(QPaintEvent *) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    // The theme's own colour for a row.
    QColor themes(int row) const;
    QColor chosen(int row) const;
    void place();
    void showValues();

    Settings *m_settings;
    OrigamiClient *m_client;
    QList<QLineEdit *> m_fields;
    QPoint m_hot{-1, -1};
};
