#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QHash>
#include <QImage>
#include <QJsonObject>
#include <QTimer>
#include <QVariantMap>
#include <QFileDialog>

#include <kvs/ColorMapBar>
#include <kvs/Label>
#include <kvs/OrientationAxis>
#include <kvs/StochasticRenderingCompositor>
#include <kvs/qt/Application>
#include "Screen.h" // <kvs/qt/Screen>

#include "VizMode.h"
#include "WebSocketPair.h"

#ifdef OPENXR_SCREEN
#include "VRHandControllerListener.h"
#endif

#include "ColorMapSelectorToolBar.h"
#include "PlayBackControlToolBar.h"
#include "TimeStepControlToolBar.h"
#include "TotalParticlesToolBar.h"

#include "AnimationControl.h"
#include "Communication.h"
#include "GlyphEditor.h"
#include "ObjectEditor.h"
#include "PlotOverLineEditor.h"
#include "PlotOverTimeEditor.h"
#include "PointSizeControl.h"
#include "Preference.h"
#include "RepetitionLevelControl.h"
#include "ShadingControl.h"
#include "EnsembleTransferFunctionEditor.h"
#include "TransferFunctionEditor.h"
#include "VolumeTransform.h"
#include "MCPWidget.h"

class QThread;
class MCPWorker;

namespace Ui
{
class MainWindow;
}

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow( kvs::qt::Application& app, QWidget *parent = nullptr );
    ~MainWindow();

signals:
    void mcpCommandCompleted( const QString& requestId, const QVariantMap& result,
                              const QString& code, const QString& message, const QImage& screenshot );
    void screenInitialized();
    void updateInitialRepetitionLevel();
    void load( const QString& filePath ); // KPI
    void save( const QString& filePath ); // KPI

public slots:
    void onUpdateFocus( kvs::Vec3 resultMinObjectCoords, kvs::Vec3 resultMaxObjectCoords );
    void onUpdateStatusBarMessage( const QString& message );
    void onUpdateServerState( const bool serverState ); // true: 接続中 , false: 未接続

    // ObjectEditor
    void onUpdateNumberOfVector( const int numberOfVector );

private:
    static constexpr int k_default_repetition_level  = 4;
    static constexpr int k_default_screen_resolution = 620;

    Ui::MainWindow *ui;

    kvs::qt::jaea::Screen* m_screen                  = nullptr;
    kvs::StochasticRenderingCompositor* m_compositor = nullptr;
    kvs::ColorMapBar* m_color_map_bar                = nullptr;
    kvs::OrientationAxis* m_orientation_axis         = nullptr;
    kvs::Label* m_fps_label                          = nullptr;
    kvs::Label* m_time_step_label                    = nullptr;
    kvs::PolygonObject* m_dummy_object               = nullptr;

    WebSocketPair* m_web_sockets = nullptr;
    Viz::Mode* m_viz_mode        = nullptr;

#ifdef OPENXR_SCREEN
    VRHandControllerListener* m_vr_listener;
#endif

    QAction* m_load_action = nullptr; // KPI
    QAction* m_save_action = nullptr; // KPI

    // ToolBar
    ColorMapSelectorToolBar* m_color_map_bar_selector_tool_bar = nullptr; // KPI
    PlayBackControlToolBar*  m_play_back_control_tool_bar      = nullptr; //     WebSocket Operator
    TimeStepControlToolBar*  m_time_step_control_tool_bar      = nullptr; // KPI WebSocket Operator
    TotalParticlesToolBar*   m_total_particles_tool_bar        = nullptr;

    // Action
    QAction* m_animation_control_action        = nullptr;
    QAction* m_communication_action            = nullptr;
    QAction* m_glyph_editor_action             = nullptr;
    QAction* m_object_editor_action            = nullptr;
    QAction* m_plot_over_line_editor_action    = nullptr;
    QAction* m_plot_over_time_editor_action    = nullptr;
    QAction* m_point_size_control_action       = nullptr;
    QAction* m_preference_action               = nullptr;
    QAction* m_repetition_level_control_action = nullptr;
    QAction* m_shading_control_action                   = nullptr;
    QAction* m_ensemble_transfer_function_editor_action = nullptr;
    QAction* m_transfer_function_editor_action          = nullptr;
    QAction* m_volume_transform_action                  = nullptr;

    // Widget
    AnimationControl* m_animation_control              = nullptr; // KPI
    Communication* m_communication                     = nullptr; // KPI WebSocket Operator
    GlyphEditor* m_glyph_editor                        = nullptr; // KPI WebSocket Operator
    ObjectEditor* m_object_editor                      = nullptr; // KPI WebSocket Operator
    PlotOverLineEditor* m_plot_over_line_editor        = nullptr; // KPI WebSocket Operator
    PlotOverTimeEditor* m_plot_over_time_editor        = nullptr; // KPI WebSocket Operator
    PointSizeControl* m_point_size_control             = nullptr; // KPI
    Preference* m_preference                           = nullptr;
    RepetitionLevelControl* m_repetition_level_control = nullptr; // KPI
    ShadingControl* m_shading_control                  = nullptr; // KPI
    EnsembleTransferFunctionEditor* m_ensemble_transfer_function_editor = nullptr;
    TransferFunctionEditor* m_transfer_function_editor = nullptr; // KPI WebSocket Operator
    VolumeTransform* m_volume_transform                = nullptr; // KPI
    MCPWidget* m_mcp_widget = nullptr;
    QThread* m_mcp_thread = nullptr;
    MCPWorker* m_mcp_worker = nullptr;

    // Initializer
    void initializeToolBar();
    void initializeMenuBar();

    void initializeAnimationControl();
    void initializeCommunication();
    void initializeGlyphEditor();
    void initializeObjectEditor();
    void initializePlotOverLineEditor();
    void initializePlotOverTimeEditor();
    void initializePointSizeControl();
    void initializePreference();
    void initializeRepetitionLevelControl();
    void initializeShadingControl();
    void initializeEnsembleTransferFunctionEditor();
    void initializeTransferFunctionEditor();
    void initializeVolumeTransform();
    void initializeMCP();
    void stopMCP();

#ifndef OPENXR_SCREEN
    struct MCPCommandResult
    {
        QVariantMap result;
        QString code;
        QString message;
        QImage screenshot{};
        bool deferred = false;
    };

    using MCPCommandHandler = MCPCommandResult (MainWindow::*)( const QString&, const QJsonObject& );
    static const QHash<QString, MCPCommandHandler>& mcpCommandHandlers();
    void handleMCPCommand( const QString& requestId, const QString& command, const QJsonObject& arguments );
    MCPCommandResult handleMCPGetState( const QString&, const QJsonObject& );
    MCPCommandResult handleMCPSetGlyphParameter( const QString& requestId, const QJsonObject& arguments );
    MCPCommandResult checkMCPGlyphRefresh() const;
    QVariantMap mcpGlyphResult( bool changed, int timeStep ) const;
    void startMCPGlyphRefresh();
    void finishMCPGlyph( const QString& code = {}, const QString& message = {} );
    MCPCommandResult handleMCPGetPlotOverLineResult( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetPlotOverLinePoints( const QString& requestId, const QJsonObject& arguments );
    MCPCommandResult handleMCPGetPlotOverTimeResult( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetPlotOverTimePoint( const QString& requestId, const QJsonObject& arguments );
    MCPCommandResult handleMCPTransferOperator( const QString& requestId, const QJsonObject& arguments );
    MCPCommandResult handleMCPSendChat( const QString& requestId, const QJsonObject& arguments );
    MCPCommandResult handleMCPGetChatLog( const QString&, const QJsonObject& );
    MCPCommandResult handleMCPAddShareView( const QString& requestId, const QJsonObject& );
    MCPCommandResult handleMCPGetShareList( const QString&, const QJsonObject& );
    MCPCommandResult handleMCPApplyShareView( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPGetScreenshot( const QString&, const QJsonObject& );
    MCPCommandResult handleMCPListColorMapPresets( const QString&, const QJsonObject& );
    MCPCommandResult handleMCPSetColorMapPreset( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetOpacityMapExpression( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetOpacityMapControlPoints( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetTransferFunctionRange( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetTransferFunctionVariable( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetColorMapSelectorToolBar( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetRepetitionLevel( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetAnimationImageCapture( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetAnimationInterpolation( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPGetAnimationKeyFrame( const QString&, const QJsonObject& );
    MCPCommandResult handleMCPDeleteAnimationKeyFrame( const QString&, const QJsonObject& );
    MCPCommandResult handleMCPDeleteAnimationAllKeyFrames( const QString&, const QJsonObject& );
    MCPCommandResult handleMCPPlayAnimation( const QString&, const QJsonObject& );
    MCPCommandResult handleMCPSaveAnimationKeyFrames( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPLoadAnimationKeyFrames( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetPointSize( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetColorMapBar( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetOrientationAxis( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetBackGroundColor( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetResolution( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetLabel( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetFontColor( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetShading( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetVolumeTransform( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPLoadObject( const QString& requestId, const QJsonObject& arguments );
    MCPCommandResult handleMCPDeleteObject( const QString& requestId, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetDisplay( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetKeepInitial( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetKeepFinal( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetFocus( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetObjectColor( const QString& requestId, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetObjectOpacity( const QString& requestId, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetParticleLimit( const QString& requestId, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetObjectCoordinate( const QString& requestId, const QJsonObject& arguments );
    MCPCommandResult handleMCPSetObjectExport( const QString& requestId, const QJsonObject& arguments );
    MCPCommandResult handleMCPOperateTimeStepControlToolBar( const QString&, const QJsonObject& arguments );
    MCPCommandResult handleMCPOperatePlayBackControlToolBar( const QString& requestId, const QJsonObject& arguments );
    void finishMCPPlayBackControlToolBarOperation( QVariantMap result, const QString& code = {}, const QString& message = {} );
    MCPCommandResult handleMCPConnect( const QString& requestId, const QJsonObject& arguments );
    void onMCPServerConnectionFinished( bool connected, const QString& code, const QString& message );
    MCPCommandResult handleMCPInitialize( const QString& requestId, const QJsonObject& arguments );
    void onMCPInitializationFinished( const QString& requestId, const QString& pointObjectUuid,
                                      const QString& code, const QString& message );
    MCPCommandResult handleMCPDisconnect( const QString& requestId, const QJsonObject& );
    void onMCPServerDisconnectionFinished( const QString& code, const QString& message );
    QString m_mcp_connection_request_id;
    QString m_mcp_disconnection_request_id;
    QString m_mcp_play_back_control_request_id;
    QString m_mcp_play_back_control_button;
    QTimer m_mcp_play_back_control_timer;
    QTimer m_mcp_glyph_timer;
    QString m_mcp_glyph_request_id;
    QVariant m_mcp_glyph_applied;
    bool m_mcp_glyph_changed = false;
    int m_mcp_glyph_initial_step = -1;
    int m_mcp_glyph_time_step = -1;
    bool m_glyph_refresh_pending = false;
    QString m_mcp_glyph_refresh_id;
#endif

    void initializeShaderAndFonts();

private slots:
    void onAnimationControl()       { m_animation_control->show();        }
    void onCommunication()          { m_communication->show();            }
    void onGlyphEditor()            { m_glyph_editor->show();             }
    void onObjectEditor()           { m_object_editor->show();            }
    void onPlotOverLineEditor()     { m_plot_over_line_editor->show();    }
    void onPlotOverTimeEditor()     { m_plot_over_time_editor->show();    }
    void onPointSizeControl()       { m_point_size_control->show();       }
    void onPreference()             { m_preference->show();               }
    void onRepetitionLevelControl() { m_repetition_level_control->show(); }
    void onShadingControl()         { m_shading_control->show();          }
    void onEnsembleTransferFunctionEditor() { m_ensemble_transfer_function_editor->show(); }
    void onTransferFunctionEditor() { m_transfer_function_editor->show(); }
    void onVolumeTransform()        { m_volume_transform->show();         }
    void onUpdateIsEnsemble( bool isEnsemble );

    void onLoad(); // KPI
    void onSave(); // KPI
};

#endif // MAINWINDOW_H
