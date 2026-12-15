#ifndef GLYPHEDITOR_H
#define GLYPHEDITOR_H

#include <QDialog>
#include <QSpinBox>
#include <QGridLayout>
#include <QJsonObject>
#include <QVariant>

#include "ColorMapEditor.h"

#include "WebSocketPair.h"

#include "../../Shared/JsonKeys.h"
#include "../../Shared/GlyphParameter.h"

namespace Ui
{
class GlyphEditor;
}

class GlyphEditor : public QDialog
{
    Q_OBJECT

public:
    explicit GlyphEditor( WebSocketPair* websockets, QWidget *parent = nullptr );
    ~GlyphEditor();
    void reset();
    QVariant appliedSettings() const;
    QString prepareMCPApply( const QJsonObject& arguments, QJsonObject& diff, QString& message ) const;
    bool beginMCPApply( const QJsonObject& diff );
    void cancelMCPApply( bool uncertain );

signals:
    void updateStatusBarMessage( const QString& message );
    void glyphParameterUpdate();
    void glyphSettingsInvalidated();
    void mcpGlyphApplyFinished( const QString& code, const QString& message );

public slots:
    void onOperatorStateUpdate( const bool operatorState ); // true: 権限有り, false: 権限無し

    void onUpdateNumberOfVector( const int numberOfVector );

    // NOTE:テキストソケット用
    void onReceiveGlyphParameter( const QJsonObject& payload, bool isInitialization );
    // void onReceiveGlyphParameter( const QJsonObject& payload );

    void onLoadParameter( const QString& filePath ); // KPI
    void onSaveParameter( const QString& filePath ); // KPI

private:
    Ui::GlyphEditor *ui;

    WebSocketPair* m_web_sockets = nullptr;

    bool m_is_operator           = true;

    QStringList m_variable_list;
    ColorMapEditor m_color_map_editor;

    struct GlyphUiSnapshot
    {
        int type = 0;
        double scaleFactor = 1.0;

        int dir1 = 0;
        int dir2 = 0;
        int dir3 = 0;

        GlyphParameter::DataMode sizeMode = GlyphParameter::DataMode::Constant;
        QVector<int> sizeVariables;

        GlyphParameter::DistributionMode distributionMode = GlyphParameter::DistributionMode::UniformDistribution;
        int numberOfSamplePoints = 0;
        int seed = 0;
        int stride = 1;

        QVector<QColor> colorMap;

        GlyphParameter::DataMode colorDataMode = GlyphParameter::DataMode::Constant;
        QVector<int> colorDataVariables;
    };

    GlyphUiSnapshot m_last_snap_shot;
    bool m_has_last_snap_shot = false;

    bool m_has_initial_settings = false;
    bool m_apply_uncertain = false;
    bool m_color_map_editing = false;
    QString m_apply_id;
    QJsonObject m_pending_settings;
    QJsonObject m_expected_apply_settings;
    QJsonObject m_wire_settings;

    bool hasUnappliedChanges() const;
    void invalidateSettings();
    void applyUiPayload( const QJsonObject& payload );
    void applyUiPayloadWithDirections( const QJsonObject& payload, bool updateModeUi = true );
    bool sendApply( QJsonObject diff, const QString& applyId = {} );
    static QJsonObject settingsDiff( const GlyphUiSnapshot& now, const GlyphUiSnapshot* previous = nullptr );
    GlyphUiSnapshot captureUiSnapshot() const;
    static QVector<int> captureVariableIndicesFromGrid( const QGridLayout* grid, int count );
    static bool fuzzyEqual( double a, double b );

    // NOTE:updateUI
    void updateUiEnableState( const bool isVariableArray, QGridLayout* gridLayout );
    void updateVariableGridLayout( QSpinBox* spinBox, QGridLayout* grid );

private slots:
    void onDirectionComboBoxIndexChanged();
    void onSizeUiState();
    void onSizeNumberOfVariableValueChanged();
    void onColorMapEditorClicked();
    void onColorDataUiState();
    void onColorDataNumberOfVariableValueChanged();
    void onApply();
};

#endif // GLYPHEDITOR_H
