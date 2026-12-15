#pragma once

#include <QMap>
#include <QWidget>

#include "origamiclient.h"

class ChipRow;
class Ink;
class PaperButton;
class PaperDropdown;
class QLineEdit;
class ThemePreviewCanvas;

// Interactive custom theme creator & editor: build a complete Omarchy theme
// from scratch, fork any installed theme, extract a palette from a wallpaper
// with selectable Matugen scheme & seed, import Base16 YAML, inspect live
// desktop + terminal + WCAG contrast preview, and save/apply/delete user themes.
class ThemeStudio : public QWidget {
    Q_OBJECT

public:
    explicit ThemeStudio(OrigamiClient *client, QWidget *parent = nullptr);
    void resetDraft();
    void loadTheme(const QString &id);

signals:
    void said(const QString &message, bool problem);

private:
    struct ColorField {
        QString key;
        QString label;
        QWidget *swatch = nullptr;
        QLineEdit *hex = nullptr;
    };

    void rebuildThemePicker();
    void applyDraft(const OrigamiClient::ThemeDraft &draft);
    void applyColorsToFields();
    void deriveMissingColors(bool forceDerived = false);
    void applyPreset(const QString &preset);
    void pickColor(const QString &key);
    void updatePreview();
    void updateWallpapersSummary();
    void save(bool apply);
    void extractPalette();
    void syncActions();
    enum class Job { None, Save, Extract, Delete };
    void beginJob(Job job);
    bool finishJob(Job job);
    quint64 m_revision = 0, m_jobRevision = 0;
    Job m_job = Job::None;
    bool m_loading = false;

    OrigamiClient *m_client;
    OrigamiClient::ThemeDraft m_draft;
    ThemePreviewCanvas *m_preview = nullptr;
    PaperDropdown *m_loadPicker = nullptr;
    QLineEdit *m_name = nullptr;
    ChipRow *m_mode = nullptr;
    ChipRow *m_scheme = nullptr;
    ChipRow *m_seed = nullptr;
    ChipRow *m_presets = nullptr;
    Ink *m_contrast = nullptr;
    Ink *m_wallInfo = nullptr;
    QWidget *m_surfacesBox = nullptr;
    QWidget *m_ansiBox = nullptr;
    PaperButton *m_saveBtn = nullptr;
    PaperButton *m_saveApplyBtn = nullptr;
    PaperButton *m_forkBtn = nullptr;
    PaperButton *m_deleteBtn = nullptr;
    QList<ColorField> m_fields;
    QString m_extractImage;
    QMap<QString, QString> m_otherModeColors;
    bool m_updating = false;
};
