#include "MainWindow.h"
#include "ui_MainWindow.h"
#include <QPushButton>
#include <QThread>
#include <QCoreApplication>
#include <QHash>
#include <QJsonArray>
#include <QSet>
#include <QUuid>
#include <optional>
#include <cmath>
#include <algorithm>
#include "../MCP/MCPWorker.h"
#include "../MCP/MCPState.h"
#include "../../Shared/JsonKeys.h"
#include <kvs/Background>
#include <kvs/EventTimer>
#include <kvs/PointImporter>
#include <kvs/PolygonImporter>
#include <kvs/StochasticPolygonRenderer>

namespace
{
using ShadingType = ShadingControl::Type;
using ShadingSettings = ShadingControl::Settings;

const QHash<QString, ShadingType> shadingTypes{
    { QStringLiteral( "None" ), ShadingType::Unshaded },
    { QStringLiteral( "Lambert" ), ShadingType::Lambert },
    { QStringLiteral( "Phong" ), ShadingType::Phong },
    { QStringLiteral( "Blinn-Phong" ), ShadingType::BlinnPhong }
};

const QHash<QString, double ShadingSettings::*> shadingParameters{
    { QString::fromUtf8( Protocol::Key::McpShadingAmbient ), &ShadingSettings::ambient },
    { QString::fromUtf8( Protocol::Key::McpShadingDiffuse ), &ShadingSettings::diffuse },
    { QString::fromUtf8( Protocol::Key::McpShadingSpecular ), &ShadingSettings::specular },
    { QString::fromUtf8( Protocol::Key::McpShadingShininess ), &ShadingSettings::shininess }
};

// GUI から読み取った方式と係数を MCP 応答用の項目に変換する。
QVariantMap shadingResult( const ShadingSettings& settings )
{
    QVariantMap result{ { QString::fromUtf8( Protocol::Key::McpShadingType ), shadingTypes.key( settings.type ) } };
    for( auto parameter = shadingParameters.constBegin(); parameter != shadingParameters.constEnd(); ++parameter )
    {
        result.insert( parameter.key(), settings.*( parameter.value() ) );
    }
    return result;
}

#ifndef OPENXR_SCREEN
// 描画側から凡例バーの表示と形式を読み戻す。
QVariantMap colorMapBarResult( const kvs::ColorMapBar& bar )
{
    return {
        { QString::fromUtf8( Protocol::Key::McpDisplayResult ), bar.isVisible() },
        { QString::fromUtf8( Protocol::Key::McpCaptionResult ), QString::fromStdString( bar.caption() ) },
        { QString::fromUtf8( Protocol::Key::McpOrientationTypeResult ), int( bar.orientation() ) }
    };
}

// 描画側からオリエンテーションボックスの表示と形式を読み戻す。
QVariantMap orientationAxisResult( const kvs::OrientationAxis& axis )
{
    return {
        { QString::fromUtf8( Protocol::Key::McpDisplayResult ), axis.isVisible() },
        { QString::fromUtf8( Protocol::Key::McpAxisTypeResult ), int( axis.axisType() ) },
        { QString::fromUtf8( Protocol::Key::McpBoxTypeResult ), int( axis.boxType() ) }
    };
}

// 描画側から FPS とタイムステップの表示状態を読み戻す。
QVariantMap labelResult( const kvs::Label& fps, const kvs::Label& timeStep )
{
    return {
        { QString::fromUtf8( Protocol::Key::McpShowFpsResult ), fps.isVisible() },
        { QString::fromUtf8( Protocol::Key::McpShowTimeStepResult ), timeStep.isVisible() }
    };
}

// RGB の各成分を MCP 応答用の配列に変換する。
QVariantList rgbResult( const kvs::RGBColor& color )
{
    return { int( color.r() ), int( color.g() ), int( color.b() ) };
}

// 必須の RGB 配列を検証し、全成分が有効な場合に色を返す。
std::optional<kvs::RGBColor> preferenceColorArgument( const QJsonObject& arguments )
{
    const auto components = arguments.value( QString::fromUtf8( Protocol::Key::McpPreferenceColor ) ).toArray();
    if( arguments.size() != 1 || components.size() != 3 ) return std::nullopt;

    const int red = components[0].toInt( -1 );
    const int green = components[1].toInt( -1 );
    const int blue = components[2].toInt( -1 );
    if( red < 0 || red > 255 || green < 0 || green > 255 || blue < 0 || blue > 255 )
        return std::nullopt;

    return kvs::RGBColor( red, green, blue );
}
#endif
}

MainWindow::MainWindow( kvs::qt::Application& app, QWidget *parent )
    : QMainWindow( parent )
    , ui                ( new Ui::MainWindow )
    , m_screen          ( new kvs::qt::jaea::Screen( &app ) )
    , m_compositor      ( new kvs::StochasticRenderingCompositor( m_screen->scene() ) )
    , m_color_map_bar   ( nullptr )
    , m_orientation_axis( nullptr )
    , m_fps_label       ( nullptr )
    , m_time_step_label ( nullptr )
    , m_web_sockets     ( new WebSocketPair )
    , m_viz_mode        ( new Viz::Mode( Viz::Mode::Local ) )
    // ToolBar
    , m_color_map_bar_selector_tool_bar( new ColorMapSelectorToolBar( m_screen, this ) )
    , m_play_back_control_tool_bar     ( new PlayBackControlToolBar( m_web_sockets, this ) )
    , m_time_step_control_tool_bar     ( new TimeStepControlToolBar( m_web_sockets, this ) )
    , m_total_particles_tool_bar       ( new TotalParticlesToolBar( m_screen, this ) )
    // Widget
    , m_animation_control              ( new AnimationControl( m_screen, this ) )
    , m_communication                  ( new Communication( m_screen, m_web_sockets, m_viz_mode, this ) )
    , m_glyph_editor                   ( new GlyphEditor( m_web_sockets, this ) )
    , m_object_editor                  ( new ObjectEditor( m_screen, m_web_sockets, m_viz_mode, this ) )
    , m_plot_over_line_editor          ( new PlotOverLineEditor( m_screen, m_web_sockets, this ) )
    , m_plot_over_time_editor          ( new PlotOverTimeEditor( m_screen, m_web_sockets, this ) )
    , m_point_size_control             ( new PointSizeControl( m_screen, this ) )
    , m_preference                     ( new Preference( this ) )
    , m_repetition_level_control       ( new RepetitionLevelControl( m_screen, m_compositor, m_web_sockets, m_viz_mode, this ) )
    , m_shading_control                ( new ShadingControl( m_screen, this ) )
    , m_ensemble_transfer_function_editor( new EnsembleTransferFunctionEditor( m_web_sockets, this ) )
    , m_transfer_function_editor       ( new TransferFunctionEditor( m_web_sockets, this ) )
    , m_volume_transform               ( new VolumeTransform( m_screen, this ) )
{
    ui->setupUi( this );
    setWindowTitle( QString( "pbvr_client - %1" ).arg( GIT_BRANCH_NAME ) );

    // NOTE:コンポジターの初期リピートレベルを設定
    m_compositor->setRepetitionLevel( k_default_repetition_level );
    m_screen->setEvent( m_compositor );

    // NOTE:スクリーンの初期サイズを設定、レイアウト管理下に置く( w, h )
    m_screen->setFixedSize( k_default_screen_resolution, k_default_screen_resolution );
    ui->screenArea->addWidget( m_screen );

    m_color_map_bar    = new kvs::ColorMapBar( m_screen );
    m_orientation_axis = new kvs::OrientationAxis( m_screen, m_screen->scene() );
    m_fps_label        = new kvs::Label( m_screen );
    m_time_step_label  = new kvs::Label( m_screen );

    // NOTE:Screenのシグナルスロット接続
    {
        connect( m_screen, &kvs::qt::jaea::Screen::addKeyFrameAdd    , m_animation_control    , &AnimationControl::onAddKeyFrameAdd );
        connect( m_screen, &kvs::qt::jaea::Screen::removeLastKeyFrame, m_animation_control    , &AnimationControl::onRemoveLastKeyFrame );
        connect( m_screen, &kvs::qt::jaea::Screen::clearKeyFrame     , m_animation_control    , &AnimationControl::onClearKeyFrame );
        connect( m_screen, &kvs::qt::jaea::Screen::playKeyFrame      , m_animation_control    , &AnimationControl::onPlayKeyFrame );
        connect( m_screen, &kvs::qt::jaea::Screen::loadKeyFrameFile  , m_animation_control    , &AnimationControl::onLoadKeyFrameFile );
        connect( m_screen, &kvs::qt::jaea::Screen::saveKeyFrameFile  , m_animation_control    , &AnimationControl::onSaveKeyFrameFile );
        connect( m_screen, &kvs::qt::jaea::Screen::updateTranslation , m_plot_over_line_editor, &PlotOverLineEditor::onUpdateTranslation );
        connect( m_screen, &kvs::qt::jaea::Screen::updateTranslation , m_plot_over_time_editor, &PlotOverTimeEditor::onUpdateTranslation );
    }

    // NOTE:MainWindowのシグナルスロット接続
    {
        connect( this, &MainWindow::screenInitialized           , m_preference              , &Preference::onScreenInitialized );
        connect( this, &MainWindow::updateInitialRepetitionLevel, m_repetition_level_control, &RepetitionLevelControl::onUpdateCurrentRepetitionLevel );

        m_load_action = new QAction( tr( "Load" ), this );
        connect( m_load_action, &QAction::triggered, this, &MainWindow::onLoad );
        ui->menuPBVRClient->addAction( m_load_action );

        m_save_action = new QAction( tr( "Save" ), this );
        connect( m_save_action, &QAction::triggered, this, &MainWindow::onSave );
        ui->menuPBVRClient->addAction( m_save_action );

        // KPI
        connect(
            this,
            &MainWindow::load,
            this,
            [this]( const QString& filePath )
            {
                if( m_time_step_control_tool_bar      ) m_time_step_control_tool_bar     ->onLoadParameter( filePath );
                if( m_color_map_bar_selector_tool_bar ) m_color_map_bar_selector_tool_bar->onLoadParameter( filePath );
                if( m_animation_control               ) m_animation_control              ->onLoadParameter( filePath );
                if( m_communication                   ) m_communication                  ->onLoadParameter( filePath );
                if( m_glyph_editor                    ) m_glyph_editor                   ->onLoadParameter( filePath );
                if( m_object_editor                   ) m_object_editor                  ->onLoadParameter( filePath );
                if( m_plot_over_line_editor           ) m_plot_over_line_editor          ->onLoadParameter( filePath );
                if( m_plot_over_time_editor           ) m_plot_over_time_editor          ->onLoadParameter( filePath );
                if( m_point_size_control              ) m_point_size_control             ->onLoadParameter( filePath );
                if( m_repetition_level_control        ) m_repetition_level_control       ->onLoadParameter( filePath );
                if( m_shading_control                 ) m_shading_control                ->onLoadParameter( filePath );
                if( m_transfer_function_editor        ) m_transfer_function_editor       ->onLoadParameter( filePath );
                if( m_volume_transform                ) m_volume_transform               ->onLoadParameter( filePath );
            }
            );
        connect(
            this,
            &MainWindow::save,
            this,
            [this]( const QString& filePath )
            {
                if( m_time_step_control_tool_bar      ) m_time_step_control_tool_bar     ->onSaveParameter( filePath );
                if( m_color_map_bar_selector_tool_bar ) m_color_map_bar_selector_tool_bar->onSaveParameter( filePath );
                if( m_animation_control               ) m_animation_control              ->onSaveParameter( filePath );
                if( m_communication                   ) m_communication                  ->onSaveParameter( filePath );
                if( m_glyph_editor                    ) m_glyph_editor                   ->onSaveParameter( filePath );
                if( m_object_editor                   ) m_object_editor                  ->onSaveParameter( filePath );
                if( m_plot_over_line_editor           ) m_plot_over_line_editor          ->onSaveParameter( filePath );
                if( m_plot_over_time_editor           ) m_plot_over_time_editor          ->onSaveParameter( filePath );
                if( m_point_size_control              ) m_point_size_control             ->onSaveParameter( filePath );
                if( m_repetition_level_control        ) m_repetition_level_control       ->onSaveParameter( filePath );
                if( m_shading_control                 ) m_shading_control                ->onSaveParameter( filePath );
                if( m_transfer_function_editor        ) m_transfer_function_editor       ->onSaveParameter( filePath );
                if( m_volume_transform                ) m_volume_transform               ->onSaveParameter( filePath );
            }
            );
    }

    // NOTE:ToolBarの初期化
    initializeToolBar();
    initializeMenuBar();

    // NOTE:Action & Widgetの初期化
    initializeAnimationControl();
    initializeCommunication();
    initializeGlyphEditor();
    initializeObjectEditor();
    initializePlotOverLineEditor();
    initializePlotOverTimeEditor();
    initializePointSizeControl();
    initializePreference();
    initializeRepetitionLevelControl();
    initializeShadingControl();
    initializeEnsembleTransferFunctionEditor();
    initializeTransferFunctionEditor();
    initializeVolumeTransform();

    this->show();

    // NOTE:描画リソース(Shader/Font)の初期化
    initializeShaderAndFonts();

    emit screenInitialized();

#ifdef OPENXR_SCREEN
    m_vr_listener = new VRHandControllerListener( m_screen );
    m_screen->addEvent( m_vr_listener );
    connect( m_vr_listener, &VRHandControllerListener::drawVRPlotOverLine          , m_plot_over_line_editor, &PlotOverLineEditor::onDrawVRPlotOverLine );
    connect( m_vr_listener, &VRHandControllerListener::toggleShowHideVRPlotOverLine, m_plot_over_line_editor, &PlotOverLineEditor::onToggleShowHideVRPlotOverLine );

    connect( m_vr_listener, &VRHandControllerListener::drawVRPlotOverTime          , m_plot_over_time_editor, &PlotOverTimeEditor::onDrawVRPlotOverTime );
    connect( m_vr_listener, &VRHandControllerListener::toggleShowHideVRPlotOverTime, m_plot_over_time_editor, &PlotOverTimeEditor::onToggleShowHideVRPlotOverTime );
    
    connect( m_vr_listener, &VRHandControllerListener::toggleShowHideSharePoint    , m_communication        , &Communication::onToggleShowHideSharePoint );
    connect( m_vr_listener, &VRHandControllerListener::drawVRSharePoint            , m_communication        , &Communication::onDrawVRSharePoint );
#endif

    std::vector<kvs::Real32> polygonCoords =
        {
            0.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 0.0f
        };

    std::vector<kvs::UInt32> polygonConnections =
        {
            0, 1, 2
        };

    std::vector<kvs::UInt8> polygonColors =
        {
            200, 200, 255
        };

    const kvs::Xform initializeXform = kvs::Xform(
        kvs::Mat4(
            1, 0, 0, 0,
            0, 1, 0, 0,
            0, 0, 1, 0,
            0, 0, 0, 1 ) );

    m_dummy_object = new kvs::PolygonObject();
    m_dummy_object->setName( "Dummy" );
    m_dummy_object->setXform( initializeXform );
    m_dummy_object->setCoords( kvs::ValueArray<kvs::Real32>( polygonCoords ) );
    m_dummy_object->setConnections( kvs::ValueArray<kvs::UInt32>( polygonConnections ) );
    m_dummy_object->setColors( kvs::ValueArray<kvs::UInt8>( polygonColors ) );
    m_dummy_object->setPolygonType( kvs::PolygonObject::Triangle );
    m_dummy_object->setColorType( kvs::PolygonObject::PolygonColor );
    m_dummy_object->setNormalType( kvs::PolygonObject::VertexNormal );
    m_dummy_object->setOpacity( 128 );
    m_screen->registerObject( m_dummy_object, new kvs::StochasticPolygonRenderer() );
    initializeMCP();
}

MainWindow::~MainWindow()
{
    stopMCP(); // Finish file work before deleting scene, mode or GUI objects.
    if ( m_compositor && m_compositor->eventTimer() )
    {
        m_compositor->eventTimer()->stop();
        delete m_compositor->eventTimer();
        m_compositor->setEventTimer( nullptr );
    }

    m_web_sockets->binary()->close();
    m_web_sockets->text()->close();
    delete m_viz_mode;
    delete m_web_sockets;
    delete m_time_step_label;
    delete m_fps_label;
    delete m_orientation_axis;
    delete m_color_map_bar;
    delete m_compositor;
    delete m_screen;
    delete ui;
}

void MainWindow::initializeMCP()
{
    m_mcp_widget = new MCPWidget( this );
    addDockWidget( Qt::LeftDockWidgetArea, m_mcp_widget );
    m_mcp_widget->hide();
    ui->menuTools->addAction( m_mcp_widget->toggleViewAction() );
#ifdef OPENXR_SCREEN
    m_mcp_widget->appendEntry( "error", "MCP currently supports the normal screen only" );
#else
    m_mcp_thread = new QThread( this );
    const auto& handlers = mcpCommandHandlers();
    m_mcp_worker = new MCPWorker( QSet<QString>( handlers.keyBegin(), handlers.keyEnd() ) );
    m_mcp_worker->moveToThread( m_mcp_thread );
    connect( m_mcp_thread, &QThread::started, m_mcp_worker, &MCPWorker::start );
    connect( m_mcp_thread, &QThread::finished, m_mcp_worker, &QObject::deleteLater );
    connect( m_mcp_worker, &MCPWorker::logEntry, m_mcp_widget,
             &MCPWidget::appendEntry, Qt::QueuedConnection );
    connect( this, &MainWindow::mcpCommandCompleted, m_mcp_worker,
             &MCPWorker::complete, Qt::QueuedConnection );
    connect( m_mcp_worker, &MCPWorker::commandRequested, this,
             &MainWindow::handleMCPCommand, Qt::QueuedConnection );
    connect( m_plot_over_line_editor, &PlotOverLineEditor::mcpApplyFinished, this,
             [this]( const QString& requestId, const QVariantMap& result, const QString& code, const QString& message ) {
                 emit mcpCommandCompleted( requestId, result, code, message, {} );
             } );
    connect( m_plot_over_time_editor, &PlotOverTimeEditor::mcpApplyFinished, this,
             [this]( const QString& requestId, const QVariantMap& result, const QString& code, const QString& message ) {
                 emit mcpCommandCompleted( requestId, result, code, message, {} );
             } );
    connect( m_communication, &Communication::serverConnectionFinished, this,
             &MainWindow::onMCPServerConnectionFinished );
    connect( m_communication, &Communication::serverDisconnectionFinished, this,
             &MainWindow::onMCPServerDisconnectionFinished );
    connect( m_communication, &Communication::mcpInitializationFinished, this,
             &MainWindow::onMCPInitializationFinished );
    connect( m_communication, &Communication::mcpCommunicationFinished, this,
             [this]( const QString& requestId, const QVariantMap& result, const QString& code, const QString& message ) {
                 emit mcpCommandCompleted( requestId, result, code, message, {} );
             } );
    connect( m_object_editor, &ObjectEditor::mcpObjectLoadFinished, this,
             [this]( const QString& requestId, const QString& code, const QString& message ) {
                 QVariantMap result;
                 if( code.isEmpty() ) result.insert( QString::fromUtf8( Protocol::Key::McpObjectRegistered ), true );
                 emit mcpCommandCompleted( requestId, result, code, message, {} );
             } );
    connect( m_object_editor, &ObjectEditor::mcpObjectDeleteFinished, this,
             [this]( const QString& requestId, const ObjectEditor::ObjectUpdateResult& response ) {
                 emit mcpCommandCompleted( requestId, response.result, response.code, response.message, {} );
             } );
    connect( m_object_editor, &ObjectEditor::mcpObjectColorFinished, this,
             [this]( const QString& requestId, const ObjectEditor::ObjectColorResult& response ) {
                 emit mcpCommandCompleted( requestId, response.result, response.code, response.message, {} );
             } );
    connect( m_object_editor, &ObjectEditor::mcpObjectOpacityFinished, this,
             [this]( const QString& requestId, const ObjectEditor::ObjectUpdateResult& response ) {
                 emit mcpCommandCompleted( requestId, response.result, response.code, response.message, {} );
             } );
    connect( m_object_editor, &ObjectEditor::mcpParticleLimitFinished, this,
             [this]( const QString& requestId, const ObjectEditor::ObjectUpdateResult& response ) {
                 emit mcpCommandCompleted( requestId, response.result, response.code, response.message, {} );
             } );
    connect( m_object_editor, &ObjectEditor::mcpObjectCoordinateFinished, this,
             [this]( const QString& requestId, const ObjectEditor::ObjectUpdateResult& response ) {
                 emit mcpCommandCompleted( requestId, response.result, response.code, response.message, {} );
             } );
    connect( m_time_step_control_tool_bar, &TimeStepControlToolBar::dataRequestCompleted, this,
             [this]( int timeStep ) {
                 finishMCPPlayBackControlToolBarOperation( { { QString::fromUtf8( Protocol::Key::TimeStep ), timeStep } } );
             } );
    connect( m_object_editor, &ObjectEditor::dataRequestDiscarded, this, [this]() {
        finishMCPPlayBackControlToolBarOperation( {}, "data_request_discarded", "The time step data request was discarded." );
    } );
    connect( m_object_editor, &ObjectEditor::glyphRefreshFinished, this,
             [this]( const QString& requestId, int timeStep, const QString& code, const QString& message ) {
        if( requestId != m_mcp_glyph_refresh_id ) return;
        if( !code.isEmpty() )
        {
            finishMCPGlyph( code, message );
            return;
        }
        if( timeStep != m_mcp_glyph_time_step )
        {
            finishMCPGlyph( "time_step_mismatch", "The applied step did not match the requested step." );
            return;
        }
        m_glyph_refresh_pending = false;
        finishMCPGlyph();
    } );
    connect( m_glyph_editor, &GlyphEditor::glyphSettingsInvalidated, this, [this]() {
        m_glyph_refresh_pending = false;
        if( !m_web_sockets->isConnected() )
            finishMCPGlyph( "server_disconnected", "The server disconnected during the Glyph operation." );
        else
            finishMCPGlyph( "data_request_discarded", "The Glyph dataset changed during the operation." );
    } );
    connect( m_object_editor, &ObjectEditor::allDataRemoved, m_glyph_editor, &GlyphEditor::reset );
    connect( m_glyph_editor, &GlyphEditor::mcpGlyphApplyFinished, this,
             [this]( const QString& code, const QString& message ) {
        if( m_mcp_glyph_request_id.isEmpty() ) return;
        if( !code.isEmpty() )
        {
            finishMCPGlyph( code, message );
            return;
        }
        m_mcp_glyph_applied = m_glyph_editor->appliedSettings();
        if( *m_viz_mode == Viz::Mode::RemoteInSitu )
        {
            m_object_editor->onGlyphParameterUpdate();
            finishMCPGlyph();
        }
        else
        {
            m_glyph_refresh_pending = true;
            startMCPGlyphRefresh();
        }
    } );
    m_mcp_glyph_timer.setSingleShot( true );
    m_mcp_glyph_timer.setTimerType( Qt::PreciseTimer );
    connect( &m_mcp_glyph_timer, &QTimer::timeout, this, [this]() {
        if( m_mcp_glyph_time_step >= 0 )
        {
            finishMCPGlyph( "time_step_timeout", "Timed out waiting for the requested time step to be applied." );
        }
        else
        {
            m_glyph_editor->cancelMCPApply( true );
            finishMCPGlyph( "glyph_apply_timeout", "The server did not acknowledge the Glyph Apply. The server Apply state is unknown." );
        }
    } );
    m_mcp_play_back_control_timer.setSingleShot( true );
    // Python 側の既定の応答期限より先に、GUI 側の待機を終了する。
    m_mcp_play_back_control_timer.setInterval( 110000 );
    connect( &m_mcp_play_back_control_timer, &QTimer::timeout, this, [this]() {
        finishMCPPlayBackControlToolBarOperation( {}, "time_step_timeout", "Timed out waiting for the requested time step to be applied." );
    } );
    connect( QCoreApplication::instance(), &QCoreApplication::aboutToQuit,
             this, &MainWindow::stopMCP );
    m_mcp_thread->start();
#endif
}

#ifndef OPENXR_SCREEN
// MCPコマンド名とGUIハンドラーの対応表を返す。
const QHash<QString, MainWindow::MCPCommandHandler>& MainWindow::mcpCommandHandlers()
{
    static const QHash<QString, MCPCommandHandler> handlers{
        { QString::fromUtf8( Protocol::Events::McpGetState ), &MainWindow::handleMCPGetState },
        { QString::fromUtf8( Protocol::Events::McpSetGlyphParameter ), &MainWindow::handleMCPSetGlyphParameter },
        { QString::fromUtf8( Protocol::Events::McpGetPlotOverLineResult ), &MainWindow::handleMCPGetPlotOverLineResult },
        { QString::fromUtf8( Protocol::Events::McpSetPlotOverLinePoints ), &MainWindow::handleMCPSetPlotOverLinePoints },
        { QString::fromUtf8( Protocol::Events::McpGetPlotOverTimeResult ), &MainWindow::handleMCPGetPlotOverTimeResult },
        { QString::fromUtf8( Protocol::Events::McpSetPlotOverTimePoint ), &MainWindow::handleMCPSetPlotOverTimePoint },
        { QString::fromUtf8( Protocol::Events::McpGetScreenshot ), &MainWindow::handleMCPGetScreenshot },
        { QString::fromUtf8( Protocol::Events::McpListColorMapPresets ), &MainWindow::handleMCPListColorMapPresets },
        { QString::fromUtf8( Protocol::Events::McpSetColorMapPreset ), &MainWindow::handleMCPSetColorMapPreset },
        { QString::fromUtf8( Protocol::Events::McpSetOpacityMapExpression ), &MainWindow::handleMCPSetOpacityMapExpression },
        { QString::fromUtf8( Protocol::Events::McpSetOpacityMapControlPoints ), &MainWindow::handleMCPSetOpacityMapControlPoints },
        { QString::fromUtf8( Protocol::Events::McpSetTransferFunctionRange ), &MainWindow::handleMCPSetTransferFunctionRange },
        { QString::fromUtf8( Protocol::Events::McpSetTransferFunctionVariable ), &MainWindow::handleMCPSetTransferFunctionVariable },
        { QString::fromUtf8( Protocol::Events::McpSetColorMapSelectorToolBar ), &MainWindow::handleMCPSetColorMapSelectorToolBar },
        { QString::fromUtf8( Protocol::Events::McpConnect ), &MainWindow::handleMCPConnect },
        { QString::fromUtf8( Protocol::Events::Initialize ), &MainWindow::handleMCPInitialize },
        { QString::fromUtf8( Protocol::Events::McpDisconnect ), &MainWindow::handleMCPDisconnect },
        { QString::fromUtf8( Protocol::Events::TransferOperator ), &MainWindow::handleMCPTransferOperator },
        { QString::fromUtf8( Protocol::Events::McpSendChat ), &MainWindow::handleMCPSendChat },
        { QString::fromUtf8( Protocol::Events::McpGetChatLog ), &MainWindow::handleMCPGetChatLog },
        { QString::fromUtf8( Protocol::Events::McpAddShareView ), &MainWindow::handleMCPAddShareView },
        { QString::fromUtf8( Protocol::Events::McpGetShareList ), &MainWindow::handleMCPGetShareList },
        { QString::fromUtf8( Protocol::Events::McpApplyShareView ), &MainWindow::handleMCPApplyShareView },
        { QString::fromUtf8( Protocol::Events::McpSetRepetitionLevel ), &MainWindow::handleMCPSetRepetitionLevel },
        { QString::fromUtf8( Protocol::Events::McpSetAnimationImageCapture ), &MainWindow::handleMCPSetAnimationImageCapture },
        { QString::fromUtf8( Protocol::Events::McpSetAnimationInterpolation ), &MainWindow::handleMCPSetAnimationInterpolation },
        { QString::fromUtf8( Protocol::Events::McpGetAnimationKeyFrame ), &MainWindow::handleMCPGetAnimationKeyFrame },
        { QString::fromUtf8( Protocol::Events::McpDeleteAnimationKeyFrame ), &MainWindow::handleMCPDeleteAnimationKeyFrame },
        { QString::fromUtf8( Protocol::Events::McpDeleteAnimationAllKeyFrames ), &MainWindow::handleMCPDeleteAnimationAllKeyFrames },
        { QString::fromUtf8( Protocol::Events::McpPlayAnimation ), &MainWindow::handleMCPPlayAnimation },
        { QString::fromUtf8( Protocol::Events::McpSaveAnimationKeyFrames ), &MainWindow::handleMCPSaveAnimationKeyFrames },
        { QString::fromUtf8( Protocol::Events::McpLoadAnimationKeyFrames ), &MainWindow::handleMCPLoadAnimationKeyFrames },
        { QString::fromUtf8( Protocol::Events::McpSetPointSize ), &MainWindow::handleMCPSetPointSize },
        { QString::fromUtf8( Protocol::Events::McpSetColorMapBar ), &MainWindow::handleMCPSetColorMapBar },
        { QString::fromUtf8( Protocol::Events::McpSetOrientationAxis ), &MainWindow::handleMCPSetOrientationAxis },
        { QString::fromUtf8( Protocol::Events::McpSetBackGroundColor ), &MainWindow::handleMCPSetBackGroundColor },
        { QString::fromUtf8( Protocol::Events::McpSetResolution ), &MainWindow::handleMCPSetResolution },
        { QString::fromUtf8( Protocol::Events::McpSetLabel ), &MainWindow::handleMCPSetLabel },
        { QString::fromUtf8( Protocol::Events::McpSetFontColor ), &MainWindow::handleMCPSetFontColor },
        { QString::fromUtf8( Protocol::Events::McpSetShading ), &MainWindow::handleMCPSetShading },
        { QString::fromUtf8( Protocol::Events::McpSetVolumeTransform ), &MainWindow::handleMCPSetVolumeTransform },
        { QString::fromUtf8( Protocol::Events::McpLoadObject ), &MainWindow::handleMCPLoadObject },
        { QString::fromUtf8( Protocol::Events::McpDeleteObject ), &MainWindow::handleMCPDeleteObject },
        { QString::fromUtf8( Protocol::Events::McpSetDisplay ), &MainWindow::handleMCPSetDisplay },
        { QString::fromUtf8( Protocol::Events::McpSetKeepInitial ), &MainWindow::handleMCPSetKeepInitial },
        { QString::fromUtf8( Protocol::Events::McpSetKeepFinal ), &MainWindow::handleMCPSetKeepFinal },
        { QString::fromUtf8( Protocol::Events::McpSetFocus ), &MainWindow::handleMCPSetFocus },
        { QString::fromUtf8( Protocol::Events::McpSetObjectColor ), &MainWindow::handleMCPSetObjectColor },
        { QString::fromUtf8( Protocol::Events::McpSetObjectOpacity ), &MainWindow::handleMCPSetObjectOpacity },
        { QString::fromUtf8( Protocol::Events::McpSetObjectCoordinate ), &MainWindow::handleMCPSetObjectCoordinate },
        { QString::fromUtf8( Protocol::Events::McpSetObjectExport ), &MainWindow::handleMCPSetObjectExport },
        { QString::fromUtf8( Protocol::Events::McpSetParticleLimit ), &MainWindow::handleMCPSetParticleLimit },
        { QString::fromUtf8( Protocol::Events::McpOperateTimeStepControlToolBar ), &MainWindow::handleMCPOperateTimeStepControlToolBar },
        { QString::fromUtf8( Protocol::Events::McpOperatePlayBackControlToolBar ), &MainWindow::handleMCPOperatePlayBackControlToolBar }
    };
    return handlers;
}

// コマンド名と引数を受け取り、GUIスレッドで処理し、要求IDとともに結果を通知する。
void MainWindow::handleMCPCommand( const QString& requestId, const QString& command,
                                   const QJsonObject& arguments )
{
    if( !m_mcp_worker ) return;

    const auto handler = mcpCommandHandlers().value( command );
    const auto response = handler
        ? (this->*handler)( requestId, arguments )
        : MCPCommandResult{ {}, "unsupported_command", "Unknown MCP command" };
    if( response.deferred ) return;
    // Only Qt value types cross threads. No scene/GUI pointers escape.
    emit mcpCommandCompleted( requestId, response.result, response.code, response.message, response.screenshot );
}

// 凡例バーの全引数を検証し、描画側で確認した値を返す。
MainWindow::MCPCommandResult MainWindow::handleMCPSetColorMapBar( const QString&, const QJsonObject& arguments )
{
    const auto display = arguments.value( QString::fromUtf8( Protocol::Key::IsDisplay ) );
    const auto caption = arguments.value( QString::fromUtf8( Protocol::Key::McpPreferenceCaption ) );
    const int orientation = arguments.value( QString::fromUtf8( Protocol::Key::McpPreferenceOrientationType ) ).toInt( -1 );
    if( arguments.size() != 3 || !display.isBool() || !caption.isString() ||
        orientation < Preference::Horizontal || orientation > Preference::Vertical )
        return { {}, "invalid_arguments", "Specify IsDisplay, Caption, and OrientationType (0 or 1)." };

    if( !m_preference->setColorMapBarSetting( display.toBool(), caption.toString(),
                                             static_cast<Preference::OrientationType>( orientation ) ) )
        return { {}, "invalid_arguments", "Caption must fit the Preference text field and contain no NUL characters." };

    const auto& bar = *m_color_map_bar;
    if( bar.isVisible() != display.toBool() || QString::fromStdString( bar.caption() ) != caption.toString() ||
        int( bar.orientation() ) != orientation )
        return { {}, "preference_apply_failed", "The color map bar settings did not match the request." };

    return { colorMapBarResult( bar ), {}, {} };
}

// オリエンテーションボックスの全引数を検証し、描画側で確認した値を返す。
MainWindow::MCPCommandResult MainWindow::handleMCPSetOrientationAxis( const QString&, const QJsonObject& arguments )
{
    const auto display = arguments.value( QString::fromUtf8( Protocol::Key::IsDisplay ) );
    const int axisType = arguments.value( QString::fromUtf8( Protocol::Key::McpPreferenceAxisType ) ).toInt( -1 );
    const int boxType = arguments.value( QString::fromUtf8( Protocol::Key::McpPreferenceBoxType ) ).toInt( -1 );
    if( arguments.size() != 3 || !display.isBool() || axisType < Preference::CorneredAxis ||
        axisType > Preference::NoneAxis || boxType < Preference::WiredBox || boxType > Preference::SolidBox )
        return { {}, "invalid_arguments", "Specify IsDisplay, AxisType (0 to 2), and BoxType (0 or 1)." };

    m_preference->setOrientationAxisSetting( display.toBool(), static_cast<Preference::AxisType>( axisType ),
                                             static_cast<Preference::BoxType>( boxType ) );
    const auto& axis = *m_orientation_axis;
    if( axis.isVisible() != display.toBool() || int( axis.axisType() ) != axisType || int( axis.boxType() ) != boxType )
        return { {}, "preference_apply_failed", "The orientation axis settings did not match the request." };

    return { orientationAxisResult( axis ), {}, {} };
}

// 背景色を検証し、シーンに適用された色を返す。
MainWindow::MCPCommandResult MainWindow::handleMCPSetBackGroundColor( const QString&, const QJsonObject& arguments )
{
    const auto color = preferenceColorArgument( arguments );
    if( !color ) return { {}, "invalid_arguments", "Specify three RGB integers from 0 to 255." };

    m_preference->setBackgroundColorSetting( QColor( color->r(), color->g(), color->b() ) );
    const auto applied = rgbResult( m_screen->scene()->background()->color() );
    if( applied != rgbResult( *color ) )
        return { {}, "preference_apply_failed", "The screen background color did not match the request." };

    return { { { QString::fromUtf8( Protocol::Key::McpColorResult ), applied } }, {}, {} };
}

// スクリーンの実寸を読み戻し、不一致の場合は実寸とともにエラーを返す。
MainWindow::MCPCommandResult MainWindow::handleMCPSetResolution( const QString&, const QJsonObject& arguments )
{
    const int width = arguments.value( QString::fromUtf8( Protocol::Key::McpWidth ) ).toInt( -1 );
    const int height = arguments.value( QString::fromUtf8( Protocol::Key::McpHeight ) ).toInt( -1 );
    if( arguments.size() != 2 || !m_preference->setResolutionSetting( width, height ) )
        return { {}, "invalid_arguments", "Specify integer Width (310 to 3840) and Height (310 to 2160)." };

    const QSize actual = m_screen->size();
    if( actual != QSize( width, height ) )
        return { {}, "resolution_mismatch",
                 QStringLiteral( "Actual screen size in logical pixels: width=%1, height=%2." )
                     .arg( actual.width() ).arg( actual.height() ) };

    return { { { QString::fromUtf8( Protocol::Key::McpViewportWidth ), actual.width() },
               { QString::fromUtf8( Protocol::Key::McpViewportHeight ), actual.height() } }, {}, {} };
}

// FPS とタイムステップの表示を適用し、両方の表示状態を確認して返す。
MainWindow::MCPCommandResult MainWindow::handleMCPSetLabel( const QString&, const QJsonObject& arguments )
{
    const auto showFps = arguments.value( QString::fromUtf8( Protocol::Key::McpPreferenceShowFps ) );
    const auto showTimeStep = arguments.value( QString::fromUtf8( Protocol::Key::McpPreferenceShowTimeStep ) );
    if( arguments.size() != 2 || !showFps.isBool() || !showTimeStep.isBool() )
        return { {}, "invalid_arguments", "Specify boolean ShowFps and ShowTimeStep." };

    m_preference->setLabelSetting( showFps.toBool(), showTimeStep.toBool() );
    if( m_fps_label->isVisible() != showFps.toBool() || m_time_step_label->isVisible() != showTimeStep.toBool() )
        return { {}, "preference_apply_failed", "The label visibility did not match the request." };

    return { labelResult( *m_fps_label, *m_time_step_label ), {}, {} };
}

// 文字色を検証し、凡例バーと両ラベルに適用された色を確認して返す。
MainWindow::MCPCommandResult MainWindow::handleMCPSetFontColor( const QString&, const QJsonObject& arguments )
{
    const auto color = preferenceColorArgument( arguments );
    if( !color ) return { {}, "invalid_arguments", "Specify three RGB integers from 0 to 255." };

    m_preference->setFontColorSetting( QColor( color->r(), color->g(), color->b() ) );
    const auto applied = rgbResult( m_color_map_bar->font().color() );
    if( applied != rgbResult( *color ) || applied != rgbResult( m_fps_label->font().color() ) ||
        applied != rgbResult( m_time_step_label->font().color() ) )
        return { {}, "preference_apply_failed", "The color map bar and label text colors did not match the request." };

    return { { { QString::fromUtf8( Protocol::Key::McpColorResult ), applied } }, {}, {} };
}

// 現在の画面と描画設定の状態を取得し、応答結果として返す。
MainWindow::MCPCommandResult MainWindow::handleMCPGetState( const QString&, const QJsonObject& )
{
    auto result = MCPState::collect( m_screen, m_compositor, *m_viz_mode,
                                     m_object_editor, m_time_step_control_tool_bar,
                                     m_total_particles_tool_bar->totalParticles() );
    result.insert( m_communication->userState() );
    result.insert( QString::fromUtf8( Protocol::Key::McpGlyph ), m_glyph_editor->appliedSettings() );
    result.insert( QString::fromUtf8( Protocol::Key::McpConnection ), m_communication->connectionState() );
    auto plotOverLine = m_plot_over_line_editor->settings();
    plotOverLine.insert( QString::fromUtf8( Protocol::Key::McpPlotHasUnappliedChanges ), m_plot_over_line_editor->hasUnappliedChanges() );
    result.insert( QString::fromUtf8( Protocol::Key::McpPlotOverLine ), plotOverLine );
    result.insert( QString::fromUtf8( Protocol::Key::McpPlayBackControl ), QVariantMap{
        { QString::fromUtf8( Protocol::Key::McpPlay ), m_play_back_control_tool_bar->buttonForControl( QStringLiteral( "play" ) )->isChecked() },
        { QString::fromUtf8( Protocol::Key::McpReverse ), m_play_back_control_tool_bar->buttonForControl( QStringLiteral( "reverse" ) )->isChecked() },
        { QString::fromUtf8( Protocol::Key::McpKeepLast ), m_play_back_control_tool_bar->buttonForControl( QStringLiteral( "keepLast" ) )->isChecked() },
        { QString::fromUtf8( Protocol::Key::McpLoop ), m_play_back_control_tool_bar->buttonForControl( QStringLiteral( "loop" ) )->isChecked() },
        { QString::fromUtf8( Protocol::Key::McpDataRequestPending ), m_time_step_control_tool_bar->isDataRequestPending() }
    } );
    result.insert( QString::fromUtf8( Protocol::Key::McpPlotOverTime ), m_plot_over_time_editor->appliedSettings() );
    result.insert( QString::fromUtf8( Protocol::Key::McpShading ), shadingResult( m_shading_control->settings() ) );
    result.insert( QString::fromUtf8( Protocol::Key::McpAnimationControl ), QVariantMap{
        { QString::fromUtf8( Protocol::Key::McpAnimationCapture ), m_animation_control->imageCaptureEnabled() },
        { QString::fromUtf8( Protocol::Key::McpAnimationImageFileName ), m_animation_control->imageFileName() },
        { QString::fromUtf8( Protocol::Key::McpAnimationInterpolation ), m_animation_control->interpolation() },
        { QString::fromUtf8( Protocol::Key::McpTotalKeyFrames ), qint64( m_animation_control->totalKeyFrames() ) },
        { QString::fromUtf8( Protocol::Key::McpTotalAnimationFrames ), m_animation_control->totalAnimationFrames() }
    } );
    const auto selection = m_color_map_bar_selector_tool_bar->currentSelection();
    result.insert( QString::fromUtf8( Protocol::Key::McpColorMapSelector ), QVariantMap{
        { QString::fromUtf8( Protocol::Key::McpColorMapSelectedLabel ), selection ? QVariant( selection->label ) : QVariant() },
        { QString::fromUtf8( Protocol::Key::McpColorMapSelectedIndex ), selection ? QVariant( selection->index ) : QVariant() }
    } );
    result.insert( QString::fromUtf8( Protocol::Key::McpColorMapBarState ), colorMapBarResult( *m_color_map_bar ) );
    result.insert( QString::fromUtf8( Protocol::Key::McpOrientationAxisState ), orientationAxisResult( *m_orientation_axis ) );
    result.insert( QString::fromUtf8( Protocol::Key::McpBackgroundColorState ), rgbResult( m_screen->scene()->background()->color() ) );
    result.insert( QString::fromUtf8( Protocol::Key::McpLabelsState ), labelResult( *m_fps_label, *m_time_step_label ) );
    result.insert( QString::fromUtf8( Protocol::Key::McpFontColorState ), rgbResult( m_color_map_bar->font().color() ) );
    return { result, {}, {} };
}

// グラフの描画元から表示中の一系列を返す。
MainWindow::MCPCommandResult MainWindow::handleMCPGetPlotOverLineResult( const QString&, const QJsonObject& arguments )
{
    if ( !arguments.isEmpty() ) return { {}, "invalid_arguments", "GetPlotOverLineResult takes no arguments." };
    return { m_plot_over_line_editor->plotResult( m_time_step_control_tool_bar->appliedTimeStep() ), {}, {} };
}

// 引数を検証し、変更がある場合は Apply、必要な場合は CS のデータ更新を待つ。
MainWindow::MCPCommandResult MainWindow::handleMCPSetGlyphParameter( const QString& requestId, const QJsonObject& arguments )
{
    if( !m_mcp_glyph_request_id.isEmpty() )
        return { {}, "glyph_apply_failed", "Another Glyph operation is still in progress." };

    QJsonObject diff;
    QString message;
    const auto code = m_glyph_editor->prepareMCPApply( arguments, diff, message );
    if( !code.isEmpty() ) return { {}, code, message };

    const bool cs = *m_viz_mode == Viz::Mode::LocalClientAndServer || *m_viz_mode == Viz::Mode::RemoteClientAndServer;
    if( !cs && *m_viz_mode != Viz::Mode::RemoteInSitu )
        return { {}, "glyph_unavailable", "Glyph settings are unavailable in the current visualization mode." };
    if( diff.isEmpty() && !( cs && m_glyph_refresh_pending ) )
        return { mcpGlyphResult( false, -1 ), {}, {} };

    if( cs )
    {
        if( !m_communication->supportsGlyphRefresh() )
            return { {}, "glyph_refresh_unsupported", "The server does not support correlated CS Glyph refresh." };
        const auto check = checkMCPGlyphRefresh();
        if( !check.code.isEmpty() ) return check;
    }

    m_mcp_glyph_request_id = requestId;
    m_mcp_glyph_initial_step = cs ? m_time_step_control_tool_bar->appliedTimeStep() : -1;
    m_mcp_glyph_changed = !diff.isEmpty();
    if( m_mcp_glyph_changed )
    {
        // Apply とデータ更新を合わせて GUI 側の 110 秒の待機時間に収める。
        m_mcp_glyph_timer.start( 10000 );
        if( !m_glyph_editor->beginMCPApply( diff ) )
        {
            m_mcp_glyph_request_id.clear();
            m_mcp_glyph_timer.stop();
            return { {}, "glyph_apply_failed", "Failed to reflect or send the Glyph settings." };
        }
    }
    else
    {
        m_mcp_glyph_applied = m_glyph_editor->appliedSettings();
        startMCPGlyphRefresh();
    }
    return { {}, {}, {}, {}, true };
}

// 現在ステップを更新する場合に限り、単発要求の前提条件を確認する。
MainWindow::MCPCommandResult MainWindow::checkMCPGlyphRefresh() const
{
    if( !m_web_sockets->isConnected() )
        return { {}, "server_disconnected", "The server is disconnected." };
    if( m_time_step_control_tool_bar->isDataRequestPending() || m_object_editor->hasInFlightDataRequest() ||
        !m_mcp_play_back_control_request_id.isEmpty() )
        return { {}, "data_request_in_progress", "Another time step data request is still in progress." };
    if( m_time_step_control_tool_bar->appliedTimeStep() < 0 )
        return { {}, "time_step_unavailable", "Display a time step before updating Glyph data in CS mode." };
    for( const auto& name : { QStringLiteral( "play" ), QStringLiteral( "reverse" ), QStringLiteral( "keepLast" ) } )
    {
        if( m_play_back_control_tool_bar->buttonForControl( name )->isChecked() )
            return { {}, "button_disabled", "Stop playback before updating Glyph data." };
    }
    if( !m_play_back_control_tool_bar->buttonForControl( QStringLiteral( "jump" ) )->isEnabled() )
        return { {}, "button_disabled", "A single time step update is disabled." };
    return {};
}

// 差分と更新ステップを適用済みの Glyph 設定と一緒に返す。
QVariantMap MainWindow::mcpGlyphResult( bool changed, int timeStep ) const
{
    return {
        { QString::fromUtf8( Protocol::Key::McpChanged ), changed },
        { QString::fromUtf8( Protocol::Key::TimeStep ), timeStep < 0 ? QVariant() : QVariant( timeStep ) },
        { QString::fromUtf8( Protocol::Key::McpGlyph ), m_mcp_glyph_applied.isValid() ?
              m_mcp_glyph_applied : m_glyph_editor->appliedSettings() }
    };
}

// 置換を通知してから、表示中のステップを既存の単発要求経路で取得する。
void MainWindow::startMCPGlyphRefresh()
{
    const auto check = checkMCPGlyphRefresh();
    if( check.code == QStringLiteral( "server_disconnected" ) )
    {
        finishMCPGlyph( check.code, check.message );
        return;
    }
    if( !m_object_editor->requestGlyphSameTimeStepReplace() )
    {
        finishMCPGlyph( "glyph_apply_failed", "Could not send the Glyph replacement request." );
        return;
    }
    if( !check.code.isEmpty() )
    {
        finishMCPGlyph( check.code, check.message );
        return;
    }

    if( m_time_step_control_tool_bar->appliedTimeStep() != m_mcp_glyph_initial_step )
    {
        finishMCPGlyph( "time_step_mismatch", "The displayed time step changed while waiting for Glyph Apply." );
        return;
    }
    const auto refreshId = QUuid::createUuid().toString( QUuid::WithoutBraces );
    m_mcp_glyph_refresh_id = refreshId;
    m_mcp_glyph_time_step = m_mcp_glyph_initial_step;
    m_mcp_glyph_timer.start( 100000 );
    if( !m_time_step_control_tool_bar->requestSingleTimeStep( m_mcp_glyph_time_step, refreshId ) )
        finishMCPGlyph( "data_request_in_progress", "Another time step data request is still in progress." );
}

// 待機を解除して元の要求に一度だけ通知する。
void MainWindow::finishMCPGlyph( const QString& code, const QString& message )
{
    if( m_mcp_glyph_request_id.isEmpty() ) return;
    const auto id = m_mcp_glyph_request_id;
    m_mcp_glyph_request_id.clear();
    m_mcp_glyph_timer.stop();
    const auto refreshId = m_mcp_glyph_refresh_id;
    m_mcp_glyph_refresh_id.clear();
    m_object_editor->cancelGlyphRefresh( refreshId );
    const auto result = code.isEmpty() ? mcpGlyphResult( m_mcp_glyph_changed, m_mcp_glyph_time_step ) : QVariantMap{};
    const auto detail = !code.isEmpty() && m_mcp_glyph_applied.isValid()
        ? QStringLiteral( "The Glyph settings were applied. " ) + message : message;
    m_mcp_glyph_time_step = -1;
    m_mcp_glyph_applied = {};
    emit mcpCommandCompleted( id, result, code, detail, {} );
}

// 始点・終点と分割数を検証し、対応する Apply 応答まで要求を保留する。
MainWindow::MCPCommandResult MainWindow::handleMCPSetPlotOverLinePoints( const QString& requestId, const QJsonObject& arguments )
{
    const auto enabled = arguments.value( QString::fromUtf8( Protocol::Key::Enable ) );
    const auto resolution = arguments.value( QString::fromUtf8( Protocol::Key::Resolution ) );
    const auto start = arguments.value( QString::fromUtf8( Protocol::Key::StartCoords ) );
    const auto end = arguments.value( QString::fromUtf8( Protocol::Key::EndCoords ) );
    if ( !enabled.isBool() || arguments.size() != 1 + !resolution.isUndefined() + !start.isUndefined() + !end.isUndefined() )
        return { {}, "invalid_arguments", "Specify boolean Enable and only Resolution, StartCoords and EndCoords." };
    if ( ( enabled.toBool() || !resolution.isUndefined() ) &&
         ( !resolution.isDouble() || resolution.toDouble() != resolution.toInt() ) )
        return { {}, "invalid_arguments", "Specify an integer Resolution." };
    for ( const auto& point : { start, end } )
    {
        if ( !enabled.toBool() && point.isUndefined() ) continue;
        if ( point.toArray().size() != 3 )
            return { {}, "invalid_arguments", "Specify three coordinates per point (X, Y, Z)." };
        for ( const auto& coord : point.toArray() )
            if ( !coord.isDouble() || !std::isfinite( coord.toDouble() ) )
                return { {}, "invalid_arguments", "Coordinates must be finite numbers." };
    }

    const auto error = m_plot_over_line_editor->applyPoints( requestId, arguments );
    if ( !error.isEmpty() ) return { {}, "plot_over_line_apply_failed", error };
    return { {}, {}, {}, {}, true };
}

// 要求件数を検証し、グラフに蓄積済みの結果を即時に返す。
MainWindow::MCPCommandResult MainWindow::handleMCPGetPlotOverTimeResult( const QString&, const QJsonObject& arguments )
{
    const int count = arguments.value( QString::fromUtf8( Protocol::Key::McpPlotTimeStepCount ) ).toInt( -1 );
    if ( arguments.size() != 1 || count < 0 )
        return { {}, "invalid_arguments", "Specify a TimeStepCount integer from 0 to 2147483647." };

    return { m_plot_over_time_editor->plotResults( count ), {}, {} };
}

// 観測点と ON/OFF を検証して Editor に渡し、Apply 応答まで要求を保留する。
MainWindow::MCPCommandResult MainWindow::handleMCPSetPlotOverTimePoint( const QString& requestId, const QJsonObject& arguments )
{
    const auto enabled = arguments.value( QString::fromUtf8( Protocol::Key::Enable ) );
    const auto coords = arguments.value( QString::fromUtf8( Protocol::Key::Coords ) ).toArray();
    if ( arguments.size() != 2 || !enabled.isBool() || coords.size() != 3 )
        return { {}, "invalid_arguments", "Specify boolean Enable and three Coords numbers (X, Y, Z)." };
    for ( const auto& coord : coords )
    {
        const double value = coord.toDouble();
        if ( !coord.isDouble() || !std::isfinite( value ) || std::abs( value ) > 1000000.0 )
            return { {}, "invalid_arguments", "Each Coords value must be a finite number from -1000000 to 1000000." };
    }

    const auto error = m_plot_over_time_editor->applyPoint(
        enabled.toBool(), coords.at( 0 ).toDouble(), coords.at( 1 ).toDouble(), coords.at( 2 ).toDouble(), requestId );
    if ( !error.isEmpty() ) return { {}, "plot_over_time_apply_failed", error };
    return { {}, {}, {}, {}, true };
}

// GUIスレッドで可視化領域を撮影し、画像または取得エラーを返す。
MainWindow::MCPCommandResult MainWindow::handleMCPGetScreenshot( const QString&, const QJsonObject& )
{
    if( !m_screen || !m_screen->isValid() )
    {
        return { {}, "screen_unavailable", "The visualization screen is not initialized" };
    }

    const auto screenshot = m_screen->grabFramebuffer();
    if( screenshot.isNull() )
    {
        return { {}, "screenshot_capture_failed", "Failed to capture the visualization screen" };
    }
    return { {}, {}, {}, screenshot };
}

// Color Map Editor の Preset タブに並ぶ色マップ名の一覧、または読み込みエラーを返す。
MainWindow::MCPCommandResult MainWindow::handleMCPListColorMapPresets( const QString&, const QJsonObject& )
{
    const QStringList presets = ColorMapEditor::presetNames();
    if( presets.isEmpty() )
    {
        return { {}, "color_map_presets_unavailable", "Failed to load the color map presets" };
    }

    QVariantMap result;
    result.insert( QString::fromUtf8( Protocol::Key::McpColorMapPresets ), presets );
    return { result, {}, {} };
}

// 伝達関数の番号とプリセット名を検証し、カラーマップの適用結果またはエラーを返す。
MainWindow::MCPCommandResult MainWindow::handleMCPSetColorMapPreset( const QString&, const QJsonObject& arguments )
{
    const auto indexValue = arguments.value( QString::fromUtf8( Protocol::Key::Index ) );
    const auto presetName = arguments.value( QString::fromUtf8( Protocol::Key::McpColorMapPreset ) ).toString();
    const int index = indexValue.toInt( -1 );
    if( arguments.size() != 2 || index < 0 || presetName.isEmpty() )
    {
        return { {}, "invalid_arguments", "Specify a non-negative integer Index and a non-empty ColorMapPreset name." };
    }

    using Result = TransferFunctionEditor::ColorMapPresetResult;
    const auto applied = m_transfer_function_editor->applyColorMapPreset( index, presetName );
    switch( applied )
    {
    case Result::NotConnected:
        return { {}, "not_connected", "Connect to the PBVR server before changing the color map." };
    case Result::Unavailable:
        return { {}, "transfer_function_unavailable", "No transfer function is available. Run initialize first." };
    case Result::Disabled:
        return { {}, "permission_denied", "Transfer Function Editor controls are disabled for this client." };
    case Result::InvalidIndex:
        return { {}, "invalid_arguments",
                 QStringLiteral( "tf_index must be less than the number of transfer functions (%1)." )
                     .arg( m_transfer_function_editor->numberOfTransferFunctions() ) };
    case Result::UnknownPreset:
        return { {}, "invalid_arguments", "Unknown color map preset. Use list_color_map_presets to get the valid names." };
    case Result::Applied:
    case Result::NotApplied:
        return { { { QString::fromUtf8( Protocol::Key::McpApplied ), applied == Result::Applied } }, {}, {} };
    }
    Q_UNREACHABLE();
}

// 伝達関数の番号と式を検証し、不透明度マップの適用結果またはエラーを返す。
MainWindow::MCPCommandResult MainWindow::handleMCPSetOpacityMapExpression( const QString&, const QJsonObject& arguments )
{
    const auto indexValue = arguments.value( QString::fromUtf8( Protocol::Key::Index ) );
    const auto expression = arguments.value( QString::fromUtf8( Protocol::Key::McpExpression ) ).toString();
    const int index = indexValue.toInt( -1 );
    if( arguments.size() != 2 || index < 0 || expression.isEmpty() )
    {
        return { {}, "invalid_arguments", "Specify a non-negative integer Index and a non-empty Expression string." };
    }

    // 式の解析が不安定になる入力を避けるため、長さと文字の種類を制限する。Python 側の制約と同じ。
    const auto isAllowed = []( const QChar c )
    {
        const auto code = c.unicode();
        return ( code >= u'0' && code <= u'9' ) || ( code >= u'A' && code <= u'Z' ) || ( code >= u'a' && code <= u'z' ) ||
               QStringLiteral( "+-*/^(). " ).contains( c );
    };
    if( expression.size() > 500 || !std::all_of( expression.cbegin(), expression.cend(), isAllowed ) )
    {
        return { {}, "invalid_arguments",
                 "Expression must be at most 500 characters and use only ASCII letters, digits, spaces, and + - * / ^ ( ) ." };
    }

    using Result = TransferFunctionEditor::OpacityMapExpressionResult;
    double minOpacity = 0.0;
    double maxOpacity = 0.0;
    const auto applied = m_transfer_function_editor->applyOpacityMapExpression( index, expression, minOpacity, maxOpacity );
    switch( applied )
    {
    case Result::NotConnected:
        return { {}, "not_connected", "Connect to the PBVR server before changing the opacity map." };
    case Result::Unavailable:
        return { {}, "transfer_function_unavailable", "No transfer function is available. Run initialize first." };
    case Result::Disabled:
        return { {}, "permission_denied", "Transfer Function Editor controls are disabled for this client." };
    case Result::InvalidIndex:
        return { {}, "invalid_arguments",
                 QStringLiteral( "tf_index must be less than the number of transfer functions (%1)." )
                     .arg( m_transfer_function_editor->numberOfTransferFunctions() ) };
    case Result::InvalidExpression:
        return { {}, "invalid_arguments",
                 "Invalid expression. Use x, numbers such as 0.5, + - * / ^ ( ), and sin, cos, tan, sqrt, log, exp." };
    case Result::UndefinedValue:
        return { {}, "invalid_arguments",
                 "The expression has no value (NaN) for some x from 0 to 1, for example sqrt or log of a negative number, or 0/0." };
    case Result::Applied:
    case Result::NotApplied:
        return { { { QString::fromUtf8( Protocol::Key::McpApplied ), applied == Result::Applied },
                   { QString::fromUtf8( Protocol::Key::McpMinOpacity ), minOpacity },
                   { QString::fromUtf8( Protocol::Key::McpMaxOpacity ), maxOpacity } }, {}, {} };
    }
    Q_UNREACHABLE();
}

// 伝達関数の番号と制御点を検証し、不透明度マップの適用結果またはエラーを返す。
MainWindow::MCPCommandResult MainWindow::handleMCPSetOpacityMapControlPoints( const QString&, const QJsonObject& arguments )
{
    const int index = arguments.value( QString::fromUtf8( Protocol::Key::Index ) ).toInt( -1 );
    const auto pointsValue = arguments.value( QString::fromUtf8( Protocol::Key::McpControlPoints ) );
    const QJsonArray pointArray = pointsValue.toArray();
    bool validPoints = pointsValue.isArray();
    QVector<QPair<double, double>> points;
    for( qsizetype i = 0; validPoints && i < pointArray.size(); ++i )
    {
        // 各点は [x, 不透明度] の 2 つの数値。
        const QJsonValue pointValue = pointArray.at( i );
        const QJsonArray pair = pointValue.toArray();
        validPoints = pointValue.isArray() && pair.size() == 2 && pair.at( 0 ).isDouble() && pair.at( 1 ).isDouble();
        if( validPoints ) points.append( { pair.at( 0 ).toDouble(), pair.at( 1 ).toDouble() } );
    }
    if( arguments.size() != 2 || index < 0 || !validPoints )
    {
        return { {}, "invalid_arguments", "Specify a non-negative integer Index and ControlPoints as an array of [x, opacity] number pairs." };
    }

    using Result = TransferFunctionEditor::OpacityMapControlPointsResult;
    double minOpacity = 0.0;
    double maxOpacity = 0.0;
    const auto applied = m_transfer_function_editor->applyOpacityMapControlPoints( index, points, minOpacity, maxOpacity );
    switch( applied )
    {
    case Result::NotConnected:
        return { {}, "not_connected", "Connect to the PBVR server before changing the opacity map." };
    case Result::Unavailable:
        return { {}, "transfer_function_unavailable", "No transfer function is available. Run initialize first." };
    case Result::Disabled:
        return { {}, "permission_denied", "Transfer Function Editor controls are disabled for this client." };
    case Result::InvalidIndex:
        return { {}, "invalid_arguments",
                 QStringLiteral( "tf_index must be less than the number of transfer functions (%1)." )
                     .arg( m_transfer_function_editor->numberOfTransferFunctions() ) };
    case Result::InvalidPoints:
        return { {}, "invalid_arguments",
                 "Specify 2 to 256 control points with x and opacity from 0 to 1, and no two points at the same x. "
                 "For a step, use two points whose x differ slightly, such as 0.5 and 0.504." };
    case Result::Applied:
    case Result::NotApplied:
        return { { { QString::fromUtf8( Protocol::Key::McpApplied ), applied == Result::Applied },
                   { QString::fromUtf8( Protocol::Key::McpMinOpacity ), minOpacity },
                   { QString::fromUtf8( Protocol::Key::McpMaxOpacity ), maxOpacity } }, {}, {} };
    }
    Q_UNREACHABLE();
}

// 伝達関数の番号と値の範囲の指定を検証し、範囲の適用結果またはエラーを返す。
MainWindow::MCPCommandResult MainWindow::handleMCPSetTransferFunctionRange( const QString&, const QJsonObject& arguments )
{
    // 色と不透明度のどちらの範囲かは、含まれているキーで判別する。キーは Transfer Function Editor がサーバへ送るものと同じ。
    const bool isColor = arguments.contains( QString::fromUtf8( Protocol::Key::ColorRangeMode ) );
    const bool isOpacity = arguments.contains( QString::fromUtf8( Protocol::Key::OpacityRangeMode ) );
    const auto modeKey = QString::fromUtf8( isColor ? Protocol::Key::ColorRangeMode : Protocol::Key::OpacityRangeMode );
    const auto userMinKey = QString::fromUtf8( isColor ? Protocol::Key::ColorUserRangeMin : Protocol::Key::OpacityUserRangeMin );
    const auto userMaxKey = QString::fromUtf8( isColor ? Protocol::Key::ColorUserRangeMax : Protocol::Key::OpacityUserRangeMax );
    const auto serverMinKey = QString::fromUtf8( isColor ? Protocol::Key::ColorServerRangeMin : Protocol::Key::OpacityServerRangeMin );
    const auto serverMaxKey = QString::fromUtf8( isColor ? Protocol::Key::ColorServerRangeMax : Protocol::Key::OpacityServerRangeMax );

    const int index = arguments.value( QString::fromUtf8( Protocol::Key::Index ) ).toInt( -1 );
    const int mode = arguments.value( modeKey ).toInt( TransferFunction::Unknown );
    const auto userMinValue = arguments.value( userMinKey );
    const auto userMaxValue = arguments.value( userMaxKey );
    const bool isUserRange = mode == TransferFunction::UserRange && arguments.size() == 4 && userMinValue.isDouble() && userMaxValue.isDouble();
    const bool isServerSide = mode == TransferFunction::ServerSide && arguments.size() == 2;
    if( isColor == isOpacity || index < 0 || ( !isUserRange && !isServerSide ) )
    {
        return { {}, "invalid_arguments",
                 "Specify Index and either ColorRangeMode or OpacityRangeMode: 1 with UserRangeMin and UserRangeMax, or 2 without them." };
    }

    using Result = TransferFunctionEditor::RangeResult;
    TransferFunctionEditor::RangeState state;
    const auto applied = m_transfer_function_editor->applyRange(
        index, isColor ? TransferFunctionEditor::RangeTarget::Color : TransferFunctionEditor::RangeTarget::Opacity,
        static_cast<TransferFunction::RangeMode>( mode ), userMinValue.toDouble(), userMaxValue.toDouble(), state );
    switch( applied )
    {
    case Result::NotConnected:
        return { {}, "not_connected", "Connect to the PBVR server before changing the range." };
    case Result::Unavailable:
        return { {}, "transfer_function_unavailable", "No transfer function is available. Run initialize first." };
    case Result::Disabled:
        return { {}, "permission_denied", "Transfer Function Editor controls are disabled for this client." };
    case Result::InvalidIndex:
        return { {}, "invalid_arguments",
                 QStringLiteral( "tf_index must be less than the number of transfer functions (%1)." )
                     .arg( m_transfer_function_editor->numberOfTransferFunctions() ) };
    case Result::InvalidRange:
        return { {}, "invalid_arguments",
                 "The range minimum must be less than the maximum after rounding to 8 decimal places, and both must be from -1e17 to 1e17." };
    case Result::Applied:
    case Result::NotApplied:
        return { { { QString::fromUtf8( Protocol::Key::McpApplied ), applied == Result::Applied },
                   { modeKey, static_cast<int>( state.mode ) },
                   { userMinKey, state.userMin },
                   { userMaxKey, state.userMax },
                   { serverMinKey, state.serverMin },
                   { serverMaxKey, state.serverMax } }, {}, {} };
    }
    Q_UNREACHABLE();
}

namespace
{
// 変数の式の誤りを、MCP のエラーメッセージにする。
QString variableExpressionMessage( const VariableEditor::ExpressionError error, const QString& detail, const int numberOfVariables )
{
    using Error = VariableEditor::ExpressionError;
    const QString names = numberOfVariables == 1 ? QStringLiteral( "q1" ) : QStringLiteral( "q1 to q%1" ).arg( numberOfVariables );
    switch( error )
    {
    case Error::Empty:
        return QStringLiteral( "Specify a variable expression such as q1." );
    case Error::UnknownName:
        return QStringLiteral( "\"%1\" cannot be used in a variable expression. Use lowercase names (x, y, z, %2, and gradients such as dq1x), numbers, "
                               "the operators + - * / ^, parentheses, and functions such as sqrt, log10 and abs." ).arg( detail, names );
    case Error::UnknownVariable:
        return QStringLiteral( "%1 does not exist in the loaded data, which has %2 variable(s). Use %3." )
            .arg( detail, QString::number( numberOfVariables ), names );
    case Error::InvalidNumber:
        return QStringLiteral( "The number %1 is too large." ).arg( detail );
    case Error::TooLong:
        return QStringLiteral( "The variable expression is too long. Use at most 127 terms, operators and functions in total." );
    case Error::Syntax:
        return ( detail.isEmpty() ? QStringLiteral( "The variable expression is incomplete at the end." )
                                  : QStringLiteral( "The variable expression is not a valid formula at \"%1\"." ).arg( detail ) )
               + QStringLiteral( " Check operators, commas and parentheses. A minus sign can be written only at the start or right after \"(\", "
                                 "so write q1*(-1) instead of q1*-1." );
    case Error::NoError:
        break;
    }
    return QStringLiteral( "The variable expression is invalid." );
}
}

// 伝達関数の番号と変数の式を検証し、変数の適用結果またはエラーを返す。
MainWindow::MCPCommandResult MainWindow::handleMCPSetTransferFunctionVariable( const QString&, const QJsonObject& arguments )
{
    // 色と不透明度のどちらの変数かは、含まれているキーで判別する。キーは Transfer Function Editor がサーバへ送るものと同じ。
    const bool isColor = arguments.contains( QString::fromUtf8( Protocol::Key::ColorVariable ) );
    const auto variableKey = QString::fromUtf8( isColor ? Protocol::Key::ColorVariable : Protocol::Key::OpacityVariable );
    const int index = arguments.value( QString::fromUtf8( Protocol::Key::Index ) ).toInt( -1 );
    const auto variableValue = arguments.value( variableKey );
    if( arguments.size() != 2 || index < 0 || !variableValue.isString() )
    {
        return { {}, "invalid_arguments", "Specify a non-negative integer Index and either ColorVariable or OpacityVariable as a string." };
    }

    using Result = TransferFunctionEditor::VariableResult;
    const QString variable = variableValue.toString();
    QString sentVariable;
    const auto applied = m_transfer_function_editor->applyVariable(
        index, isColor ? TransferFunctionEditor::VariableTarget::Color : TransferFunctionEditor::VariableTarget::Opacity, variable, sentVariable );
    switch( applied )
    {
    case Result::NotConnected:
        return { {}, "not_connected", "Connect to the PBVR server before changing the variable." };
    case Result::Unavailable:
        return { {}, "transfer_function_unavailable", "No transfer function is available. Run initialize first." };
    case Result::Disabled:
        return { {}, "permission_denied", "Transfer Function Editor controls are disabled for this client." };
    case Result::InvalidIndex:
        return { {}, "invalid_arguments",
                 QStringLiteral( "tf_index must be less than the number of transfer functions (%1)." )
                     .arg( m_transfer_function_editor->numberOfTransferFunctions() ) };
    case Result::UnknownNumberOfVariables:
        return { {}, "transfer_function_unavailable",
                 "The number of data variables has not been received from the PBVR server, so the expression cannot be checked. Run initialize first." };
    case Result::InvalidExpression:
    {
        // 誤りの内容を調べ直して、直し方が分かるメッセージにする。
        QString detail;
        const int numberOfVariables = m_transfer_function_editor->numberOfVariables();
        const auto error = VariableEditor::checkExpression( variable, numberOfVariables, &detail );
        return { {}, "invalid_arguments", variableExpressionMessage( error, detail, numberOfVariables ) };
    }
    case Result::Applied:
    case Result::NotApplied:
        return { { { QString::fromUtf8( Protocol::Key::McpApplied ), applied == Result::Applied },
                   { variableKey, sentVariable } }, {}, {} };
    }
    Q_UNREACHABLE();
}

// 指定したインデックスを凡例バーの選択に適用し、反映後の表示名とインデックスを返す。
MainWindow::MCPCommandResult MainWindow::handleMCPSetColorMapSelectorToolBar( const QString&, const QJsonObject& arguments )
{
    const int index = arguments.value( QString::fromUtf8( Protocol::Key::McpColorMapSelectorIndex ) ).toInt( -1 );
    if( arguments.size() != 1 || index < 0 )
    {
        return { {}, "invalid_arguments", "Specify one non-negative integer Index value." };
    }

    const auto selection = m_color_map_bar_selector_tool_bar->selectIndex( index );
    if( !selection )
    {
        return { {}, "invalid_arguments", "Index must refer to an available ColorMapSelectorToolBar item." };
    }
    if( selection->index != index )
    {
        return { {}, "selection_failed", "The requested ColorMapSelectorToolBar item was not selected." };
    }

    return { {
        { QString::fromUtf8( Protocol::Key::McpColorMapSelectedLabel ), selection->label },
        { QString::fromUtf8( Protocol::Key::McpColorMapSelectedIndex ), selection->index }
    }, {}, {} };
}

// 引数のリピートレベルを適用し、適用後の値またはエラーを返す。
MainWindow::MCPCommandResult MainWindow::handleMCPSetRepetitionLevel( const QString&, const QJsonObject& arguments )
{
    const auto repetitionLevelKey = QString::fromUtf8( Protocol::Key::McpRepetitionLevel );
    const int repetitionLevel = arguments.value( repetitionLevelKey ).toInt( -1 );
    using ApplyResult = RepetitionLevelControl::ApplyResult;
    const auto applied = m_repetition_level_control->applyRepetitionLevel( repetitionLevel );
    if( applied == ApplyResult::Applied )
    {
        return { { { repetitionLevelKey, static_cast<int>( m_compositor->repetitionLevel() ) } }, {}, {} };
    }
    if( applied == ApplyResult::InvalidLevel )
    {
        return { {}, "invalid_arguments", "repetition_level must be an integer in the repetition control's range" };
    }
    return { {}, "permission_denied", "Repetition level control is disabled for this client" };
}

// Image Capture の引数を検証して反映し、画面から読み戻した設定を返す。
MainWindow::MCPCommandResult MainWindow::handleMCPSetAnimationImageCapture( const QString&, const QJsonObject& arguments )
{
    const auto captureKey = QString::fromUtf8( Protocol::Key::McpAnimationCapture );
    const auto fileNameKey = QString::fromUtf8( Protocol::Key::McpAnimationImageFileName );
    const auto capture = arguments.value( captureKey );
    const auto fileName = arguments.value( fileNameKey );
    if( arguments.size() != 2 || !capture.isBool() || !fileName.isString() )
        return { {}, "invalid_arguments", "Specify a boolean image_capture and a string image_file_name." };

    if( !m_animation_control->setImageCapture( capture.toBool(), fileName.toString() ) )
        return { {}, "invalid_arguments", "image_file_name must be a base name that fits the file name field." };

    return { {
        { captureKey, m_animation_control->imageCaptureEnabled() },
        { fileNameKey, m_animation_control->imageFileName() }
    }, {}, {} };
}

// UI の許容範囲で Interpolation を設定し、反映後の値を返す。
MainWindow::MCPCommandResult MainWindow::handleMCPSetAnimationInterpolation( const QString&, const QJsonObject& arguments )
{
    const auto key = QString::fromUtf8( Protocol::Key::McpAnimationInterpolation );
    if( arguments.size() != 1 || !m_animation_control->setInterpolation( arguments.value( key ).toInt( -1 ) ) )
        return { {}, "invalid_arguments", "interpolation must be an integer in the animation control's range." };

    return { { { key, m_animation_control->interpolation() } }, {}, {} };
}

// 現在のビューを末尾に登録し、今回の操作で 1 件増えたことを確認して件数を返す。
MainWindow::MCPCommandResult MainWindow::handleMCPGetAnimationKeyFrame( const QString&, const QJsonObject& )
{
    const qsizetype before = m_animation_control->totalKeyFrames();
    m_animation_control->onAddKeyFrameAdd( m_screen->scene()->objectManager()->xform() );
    const qsizetype after = m_animation_control->totalKeyFrames();
    if( after - before != 1 )
        return { {}, "key_frame_add_failed", "The keyframe count did not increase by one." };

    return { { { QString::fromUtf8( Protocol::Key::McpTotalKeyFrames ), qint64( after ) } }, {}, {} };
}

// 末尾を削除し、今回の操作で 1 件減ったことを確認して件数を返す。
MainWindow::MCPCommandResult MainWindow::handleMCPDeleteAnimationKeyFrame( const QString&, const QJsonObject& )
{
    const qsizetype before = m_animation_control->totalKeyFrames();
    if( before == 0 )
        return { {}, "no_key_frames", "There are no animation keyframes to delete." };

    m_animation_control->onRemoveLastKeyFrame();
    const qsizetype after = m_animation_control->totalKeyFrames();
    if( before - after != 1 )
        return { {}, "key_frame_delete_failed", "The keyframe count did not decrease by one." };

    return { { { QString::fromUtf8( Protocol::Key::McpTotalKeyFrames ), qint64( after ) } }, {}, {} };
}

// 一覧を空にし、削除後の件数が 0 であることを確認して返す。
MainWindow::MCPCommandResult MainWindow::handleMCPDeleteAnimationAllKeyFrames( const QString&, const QJsonObject& )
{
    m_animation_control->onClearKeyFrame();
    const qsizetype after = m_animation_control->totalKeyFrames();
    if( after != 0 )
        return { {}, "key_frame_delete_failed", "The keyframe list is not empty after clearing it." };

    return { { { QString::fromUtf8( Protocol::Key::McpTotalKeyFrames ), qint64( after ) } }, {}, {} };
}

// 再生を開始または停止し、切り替え後の再生状態とキーフレーム件数を返す。
MainWindow::MCPCommandResult MainWindow::handleMCPPlayAnimation( const QString&, const QJsonObject& )
{
    const QString error = m_animation_control->togglePlayback();
    if( !error.isEmpty() ) return { {}, "animation_playback_failed", error };

    return { {
        { QString::fromUtf8( Protocol::Key::McpAnimationPlaying ), m_animation_control->isPlaying() },
        { QString::fromUtf8( Protocol::Key::McpTotalKeyFrames ), qint64( m_animation_control->totalKeyFrames() ) }
    }, {}, {} };
}

// アニメーションのファイルパス引数を取得し、形式が不正なら空文字列を返す。
static QString animationFilePath( const QJsonObject& arguments )
{
    if( arguments.size() != 1 ) return {};
    const QString path = arguments.value( QString::fromUtf8( Protocol::Key::McpAnimationFilePath ) ).toString();
    if( path.trimmed().isEmpty() || path.contains( QChar::Null ) || path.endsWith( '/' ) || path.endsWith( '\\' ) )
        return {};
    return path;
}

// キーフレームを .anim ファイルに確定し、確認した出力先を返す。
MainWindow::MCPCommandResult MainWindow::handleMCPSaveAnimationKeyFrames( const QString&, const QJsonObject& arguments )
{
    const QString path = animationFilePath( arguments );
    if( path.isEmpty() ) return { {}, "invalid_arguments", "Specify file_path as a nonempty file name or path." };

    QString savedPath;
    const QString error = m_animation_control->saveKeyFrames( path, savedPath );
    if( !error.isEmpty() ) return { {}, "animation_save_failed", error };

    return { { { QString::fromUtf8( Protocol::Key::McpAnimationFilePath ), savedPath } }, {}, {} };
}

// .anim の全件読み込みと一覧の置き換えを完了し、更新後の両方の件数を返す。
MainWindow::MCPCommandResult MainWindow::handleMCPLoadAnimationKeyFrames( const QString&, const QJsonObject& arguments )
{
    const QString path = animationFilePath( arguments );
    if( path.isEmpty() ) return { {}, "invalid_arguments", "Specify file_path as a nonempty file name or path." };

    const QString error = m_animation_control->loadKeyFrames( path );
    if( !error.isEmpty() ) return { {}, "animation_load_failed", error };

    return { {
        { QString::fromUtf8( Protocol::Key::McpTotalKeyFrames ), qint64( m_animation_control->totalKeyFrames() ) },
        { QString::fromUtf8( Protocol::Key::McpTotalAnimationFrames ), m_animation_control->totalAnimationFrames() }
    }, {}, {} };
}

// ポイントサイズの引数を検証して適用し、ウィジェットから読み戻した値またはエラーを返す。
MainWindow::MCPCommandResult MainWindow::handleMCPSetPointSize( const QString&, const QJsonObject& arguments )
{
    const auto pointSizeKey = QString::fromUtf8( Protocol::Key::McpPointSize );
    const auto pointSize = arguments.value( pointSizeKey );
    if( arguments.size() != 1 || !pointSize.isDouble() )
    {
        return { {}, "invalid_arguments", "Specify one numeric PointSize value." };
    }

    const auto applied = m_point_size_control->applyPointSize( pointSize.toDouble() );
    if( !applied )
    {
        return { {}, "invalid_arguments", "PointSize must fit the point size control's range and decimal precision." };
    }
    return { { { pointSizeKey, *applied } }, {}, {} };
}

// Volume Transform の全引数を検証して適用し、GUI から読み戻した設定一式またはエラーを返す。
MainWindow::MCPCommandResult MainWindow::handleMCPSetVolumeTransform( const QString&, const QJsonObject& arguments )
{
    const auto translationKey = QString::fromUtf8( Protocol::Key::McpTranslation );
    const auto scaleKey = QString::fromUtf8( Protocol::Key::McpScale );
    const auto rotationKey = QString::fromUtf8( Protocol::Key::McpRotation );
    const auto xKey = QString::fromUtf8( Protocol::Key::McpXAxis );
    const auto yKey = QString::fromUtf8( Protocol::Key::McpYAxis );
    const auto zKey = QString::fromUtf8( Protocol::Key::McpZAxis );

    const auto translation = arguments.value( translationKey ).toObject();
    const auto scale = arguments.value( scaleKey );
    const auto rotation = arguments.value( rotationKey ).toObject();
    if( arguments.size() != 3 || translation.size() != 3 || rotation.size() != 3 || !scale.isDouble() ||
        !translation.value( xKey ).isDouble() || !translation.value( yKey ).isDouble() || !translation.value( zKey ).isDouble() ||
        !rotation.value( xKey ).isDouble() || !rotation.value( yKey ).isDouble() || !rotation.value( zKey ).isDouble() )
    {
        return { {}, "invalid_arguments", "Specify numeric XAxis, YAxis and ZAxis in Translation and Rotation, and a numeric Scale." };
    }

    const auto applied = m_volume_transform->applySettings( {
        kvs::Vec3d( translation.value( xKey ).toDouble(), translation.value( yKey ).toDouble(), translation.value( zKey ).toDouble() ),
        scale.toDouble(),
        kvs::Vec3d( rotation.value( xKey ).toDouble(), rotation.value( yKey ).toDouble(), rotation.value( zKey ).toDouble() )
    } );
    if( !applied )
    {
        return { {}, "invalid_arguments", "Volume Transform values must fit the control's ranges and decimal precision." };
    }

    return { {
        { translationKey, QVariantMap{ { xKey, applied->translation.x() }, { yKey, applied->translation.y() }, { zKey, applied->translation.z() } } },
        { scaleKey, applied->scale },
        { rotationKey, QVariantMap{ { xKey, applied->rotation.x() }, { yKey, applied->rotation.y() }, { zKey, applied->rotation.z() } } }
    }, {}, {} };
}

// 指定項目を現在の Shading 設定に反映し、GUI から読み戻した設定一式またはエラーを返す。
MainWindow::MCPCommandResult MainWindow::handleMCPSetShading( const QString&, const QJsonObject& arguments )
{
    if( arguments.isEmpty() )
    {
        return { {}, "invalid_arguments", "Specify at least one shading setting." };
    }

    auto settings = m_shading_control->settings();
    const auto typeKey = QString::fromUtf8( Protocol::Key::McpShadingType );
    for( auto argument = arguments.constBegin(); argument != arguments.constEnd(); ++argument )
    {
        if( argument.key() == typeKey )
        {
            const auto type = shadingTypes.constFind( argument.value().toString() );
            if( type == shadingTypes.constEnd() )
            {
                return { {}, "invalid_arguments", "shading_type must be None, Lambert, Phong, or Blinn-Phong." };
            }
            settings.type = type.value();
            continue;
        }

        const auto parameter = shadingParameters.constFind( argument.key() );
        if( parameter == shadingParameters.constEnd() || !argument.value().isDouble() )
        {
            return { {}, "invalid_arguments", "Specify only supported numeric shading parameters." };
        }
        settings.*( parameter.value() ) = argument.value().toDouble();
    }

    if( !m_shading_control->applySettings( settings ) )
    {
        return { {}, "invalid_arguments",
                 "Ambient, diffuse and specular must be in [0, 1] and shininess in [0, 100], with at most two decimal places." };
    }

    const auto applied = shadingResult( m_shading_control->settings() );
    if( applied != shadingResult( settings ) )
    {
        return { {}, "shading_apply_failed", "The shading control did not retain the requested settings." };
    }
    return { applied, {}, {} };
}

// ファイル指定を検証し、ObjectEditor への登録と全行の適用結果を即時または非同期で返す。
MainWindow::MCPCommandResult MainWindow::handleMCPLoadObject( const QString& requestId, const QJsonObject& arguments )
{
    const auto filePath = arguments.value( QString::fromUtf8( Protocol::Key::File ) ).toString();
    if( arguments.size() != 1 || filePath.trimmed().isEmpty() || filePath.contains( QChar::Null ) )
        return { {}, "invalid_arguments", "Specify one non-empty object file path." };

    using Result = ObjectEditor::ObjectLoadResult;
    const auto loaded = m_object_editor->loadObjectFromMCP( requestId, filePath );
    switch( loaded )
    {
    case Result::Disabled:
        return { {}, "permission_denied", "ObjectEditor controls are disabled for this client." };
    case Result::UnsupportedMode:
        return { {}, "unsupported_viz_mode", "The current visualization mode does not support object loading." };
    case Result::InvalidPath:
        return { {}, "invalid_arguments", "Specify an absolute path to a file named <prefix>_<five-digit step>.<extension>." };
    case Result::LoadFailed:
        return { {}, "local_object_load_failed", "Failed to read the local object file or its initial time step." };
    case Result::ApplyFailed:
        return { {}, "object_apply_failed", "ObjectEditor could not queue the pending changes for the server." };
    case Result::NotConnected:
        return { {}, "not_connected", "Connect to the PBVR server before loading a remote object." };
    case Result::Busy:
        return { {}, "object_load_in_progress", "A remote object load is already in progress." };
    case Result::SendFailed:
        return { {}, "object_load_send_failed", "Could not queue the object load request for the server." };
    case Result::Registered:
        return { { { QString::fromUtf8( Protocol::Key::McpObjectRegistered ), true } }, {}, {} };
    case Result::NotRegistered:
        return { {}, "object_not_registered", "ObjectEditor could not confirm the object registration." };
    case Result::Pending:
    {
        MCPCommandResult response;
        response.deferred = true;
        return response;
    }
    }
    Q_UNREACHABLE();
}

// MCP の対象 UUID を検証し、ObjectEditor に削除を要求する。
MainWindow::MCPCommandResult MainWindow::handleMCPDeleteObject( const QString& requestId, const QJsonObject& arguments )
{
    const auto uuid = arguments.value( QString::fromUtf8( Protocol::Key::UUID ) ).toString();
    if( arguments.size() != 1 || uuid.trimmed().isEmpty() || uuid.contains( QChar::Null ) )
        return { {}, "invalid_arguments", "Specify a nonempty ObjectEditor UUID." };

    const auto response = m_object_editor->deleteObjectFromMCP( requestId, uuid );
    return { response.result, response.code, response.message, {}, response.pending };
}

// MCP の表示設定を検証し、対象行への反映結果またはエラーを返す。
MainWindow::MCPCommandResult MainWindow::handleMCPSetDisplay( const QString&, const QJsonObject& arguments )
{
    const auto uuid = arguments.value( QString::fromUtf8( Protocol::Key::UUID ) ).toString();
    const auto display = arguments.value( QString::fromUtf8( Protocol::Key::IsDisplay ) );
    if( arguments.size() != 2 || uuid.trimmed().isEmpty() || uuid.contains( QChar::Null ) || !display.isBool() )
        return { {}, "invalid_arguments", "Specify an ObjectEditor UUID and a boolean IsDisplay value." };

    using Result = ObjectEditor::DisplayResult;
    const auto applied = m_object_editor->setDisplay( uuid, display.toBool() );
    switch( applied )
    {
    case Result::Disabled:
        return { {}, "permission_denied", "ObjectEditor controls are disabled for this client." };
    case Result::NotFound:
        return { {}, "object_not_found", "No ObjectEditor object matches the specified UUID." };
    case Result::SendFailed:
        return { {}, "object_apply_failed", "ObjectEditor could not queue the display setting for the server." };
    case Result::Applied:
    case Result::NotApplied:
        return { { { QString::fromUtf8( Protocol::Key::McpApplied ), applied == Result::Applied } }, {}, {} };
    }
    Q_UNREACHABLE();
}

// MCP の Keep Initial 設定を検証し、適用を確認できた対象の UUID と設定値を返す。
MainWindow::MCPCommandResult MainWindow::handleMCPSetKeepInitial( const QString&, const QJsonObject& arguments )
{
    const auto uuidKey = QString::fromUtf8( Protocol::Key::UUID );
    const auto keepInitialKey = QString::fromUtf8( Protocol::Key::IsKeepInitial );
    const auto uuid = arguments.value( uuidKey ).toString();
    const auto keepInitial = arguments.value( keepInitialKey );
    if( arguments.size() != 2 || uuid.trimmed().isEmpty() || uuid.contains( QChar::Null ) || !keepInitial.isBool() )
        return { {}, "invalid_arguments", "Specify an ObjectEditor UUID and a boolean IsKeepInitial value." };

    using Result = ObjectEditor::DisplayResult;
    switch( m_object_editor->setKeepInitial( uuid, keepInitial.toBool() ) )
    {
    case Result::Disabled:
        return { {}, "permission_denied", "ObjectEditor controls are disabled for this client." };
    case Result::NotFound:
        return { {}, "object_not_found", "No ObjectEditor object matches the specified UUID." };
    case Result::SendFailed:
        return { {}, "object_apply_failed", "ObjectEditor could not queue the Keep Initial setting for the server." };
    case Result::NotApplied:
        return { {}, "object_apply_failed", "ObjectEditor could not confirm the Keep Initial setting." };
    case Result::Applied:
        return { { { uuidKey, uuid }, { keepInitialKey, keepInitial.toBool() } }, {}, {} };
    }
    Q_UNREACHABLE();
}

// MCP の Keep Final 設定を検証し、適用を確認できた対象の UUID と設定値を返す。
MainWindow::MCPCommandResult MainWindow::handleMCPSetKeepFinal( const QString&, const QJsonObject& arguments )
{
    const auto uuidKey = QString::fromUtf8( Protocol::Key::UUID );
    const auto keepFinalKey = QString::fromUtf8( Protocol::Key::IsKeepFinal );
    const auto uuid = arguments.value( uuidKey ).toString();
    const auto keepFinal = arguments.value( keepFinalKey );
    if( arguments.size() != 2 || uuid.trimmed().isEmpty() || uuid.contains( QChar::Null ) || !keepFinal.isBool() )
        return { {}, "invalid_arguments", "Specify an ObjectEditor UUID and a boolean IsKeepFinal value." };

    using Result = ObjectEditor::DisplayResult;
    switch( m_object_editor->setKeepFinal( uuid, keepFinal.toBool() ) )
    {
    case Result::Disabled:
        return { {}, "permission_denied", "ObjectEditor controls are disabled for this client." };
    case Result::NotFound:
        return { {}, "object_not_found", "No ObjectEditor object matches the specified UUID." };
    case Result::SendFailed:
        return { {}, "object_apply_failed", "ObjectEditor could not queue the Keep Final setting for the server." };
    case Result::NotApplied:
        return { {}, "object_apply_failed", "ObjectEditor could not confirm the Keep Final setting." };
    case Result::Applied:
        return { { { uuidKey, uuid }, { keepFinalKey, keepFinal.toBool() } }, {}, {} };
    }
    Q_UNREACHABLE();
}

// MCP の Focus 設定を検証し、適用を確認できた対象の UUID と設定値を返す。
MainWindow::MCPCommandResult MainWindow::handleMCPSetFocus( const QString&, const QJsonObject& arguments )
{
    const auto uuidKey = QString::fromUtf8( Protocol::Key::UUID );
    const auto focusKey = QString::fromUtf8( Protocol::Key::IsFocus );
    const auto uuid = arguments.value( uuidKey ).toString();
    const auto focus = arguments.value( focusKey );
    if( arguments.size() != 2 || uuid.trimmed().isEmpty() || uuid.contains( QChar::Null ) || !focus.isBool() )
        return { {}, "invalid_arguments", "Specify an ObjectEditor UUID and a boolean IsFocus value." };

    using Result = ObjectEditor::DisplayResult;
    switch( m_object_editor->setFocus( uuid, focus.toBool() ) )
    {
    case Result::Disabled:
        return { {}, "permission_denied", "ObjectEditor controls are disabled for this client." };
    case Result::NotFound:
        return { {}, "object_not_found", "No ObjectEditor object matches the specified UUID." };
    case Result::SendFailed:
        return { {}, "object_apply_failed", "ObjectEditor could not queue the Focus setting for the server." };
    case Result::NotApplied:
        return { {}, "object_apply_failed", "ObjectEditor could not confirm the Focus setting." };
    case Result::Applied:
        return { { { uuidKey, uuid }, { focusKey, focus.toBool() } }, {}, {} };
    }
    Q_UNREACHABLE();
}

// MCP の UUID と RGB を検証し、描画用ポリゴンの色を確認した結果を返す。
MainWindow::MCPCommandResult MainWindow::handleMCPSetObjectColor( const QString& requestId, const QJsonObject& arguments )
{
    const auto uuid = arguments.value( QString::fromUtf8( Protocol::Key::UUID ) ).toString();
    const auto color = arguments.value( QString::fromUtf8( Protocol::Key::PolygonColor ) ).toArray();
    if( arguments.size() != 2 || uuid.trimmed().isEmpty() || uuid.contains( QChar::Null ) || color.size() != 3 )
        return { {}, "invalid_arguments", "Specify an ObjectEditor UUID and three RGB integers from 0 to 255." };
    for( const auto component : color )
    {
        const int value = component.toInt( -1 );
        if( value < 0 || value > 255 )
            return { {}, "invalid_arguments", "Specify RGB integers from 0 to 255." };
    }

    const auto response = m_object_editor->setObjectColorFromMCP(
        requestId, uuid, kvs::RGBColor( color[0].toInt(), color[1].toInt(), color[2].toInt() ) );
    return { response.result, response.code, response.message, {}, response.pending };
}

// MCP の UUID と不透明度を検証し、対象ポリゴンへの適用結果を返す。
MainWindow::MCPCommandResult MainWindow::handleMCPSetObjectOpacity( const QString& requestId, const QJsonObject& arguments )
{
    const auto uuid = arguments.value( QString::fromUtf8( Protocol::Key::UUID ) ).toString();
    const double opacity = arguments.value( QString::fromUtf8( Protocol::Key::PolygonOpacity ) ).toDouble( -1.0 );
    const double normalized = std::round( opacity * 100.0 ) / 100.0;
    if( arguments.size() != 2 || uuid.trimmed().isEmpty() || uuid.contains( QChar::Null ) ||
        !std::isfinite( opacity ) || opacity < 0.0 || opacity > 1.0 || std::abs( opacity - normalized ) > 1e-9 )
        return { {}, "invalid_arguments", "Specify an ObjectEditor UUID and an opacity from 0 to 1 in increments of 0.01." };

    const auto response = m_object_editor->setObjectOpacityFromMCP( requestId, uuid, normalized );
    return { response.result, response.code, response.message, {}, response.pending };
}

// MCP の3軸の座標式を検証し、Object Editor に設定を要求する。
MainWindow::MCPCommandResult MainWindow::handleMCPSetObjectCoordinate( const QString& requestId, const QJsonObject& arguments )
{
    const auto x = arguments.value( QString::fromUtf8( Protocol::Key::CoordinateX ) );
    const auto y = arguments.value( QString::fromUtf8( Protocol::Key::CoordinateY ) );
    const auto z = arguments.value( QString::fromUtf8( Protocol::Key::CoordinateZ ) );
    if( arguments.size() != 3 || !x.isString() || !y.isString() || !z.isString() ||
        x.toString().contains( QChar::Null ) || y.toString().contains( QChar::Null ) || z.toString().contains( QChar::Null ) )
        return { {}, "invalid_arguments", "Specify three coordinate expressions as strings without null characters." };

    const auto response = m_object_editor->setObjectCoordinateFromMCP( requestId, arguments );
    return { response.result, response.code, response.message, {}, response.pending };
}

// MCP の Export 設定を検証し、Object Editor で確認した適用値を返す。
MainWindow::MCPCommandResult MainWindow::handleMCPSetObjectExport( const QString&, const QJsonObject& arguments )
{
    const auto enabled = arguments.value( QString::fromUtf8( Protocol::Key::IsExport ) );
    const auto directory = arguments.value( QString::fromUtf8( Protocol::Key::ExportDirectory ) );
    const auto path = directory.toString();
    const int expectedSize = directory.isUndefined() ? 1 : 2;
    if( !enabled.isBool() || arguments.size() != expectedSize ||
        ( !directory.isUndefined() && ( !directory.isString() || path.contains( QChar::Null ) ) ) ||
        ( enabled.toBool() && path.trimmed().isEmpty() ) )
        return { {}, "invalid_arguments", "Specify a boolean IsExport and, when enabling export, a non-empty ExportDirectory." };

    const auto response = m_object_editor->setObjectExportFromMCP( enabled.toBool(), path );
    return { response.result, response.code, response.message, {} };
}

// MCP の Particle Limit を整数として検証し、Object Editor に設定を要求する。
MainWindow::MCPCommandResult MainWindow::handleMCPSetParticleLimit( const QString& requestId, const QJsonObject& arguments )
{
    const auto value = arguments.value( QString::fromUtf8( Protocol::Key::ParticleLimit ) );
    const int particleLimit = value.toInt();
    if( arguments.size() != 1 || !value.isDouble() || value.toDouble() != particleLimit )
        return { {}, "invalid_arguments", "Specify an integer particle limit." };

    const auto response = m_object_editor->setParticleLimitFromMCP( requestId, particleLimit );
    return { response.result, response.code, response.message, {}, response.pending };
}

// MCP の設定種別と値を検証し、ツールバーの値が変わったかどうか、またはエラーを返す。
MainWindow::MCPCommandResult MainWindow::handleMCPOperateTimeStepControlToolBar( const QString&, const QJsonObject& arguments )
{
    const auto parameterName = arguments.value( QString::fromUtf8( Protocol::Key::McpParameter ) ).toString();
    const auto value = arguments.value( QString::fromUtf8( Protocol::Key::McpValue ) );
    const int setting = value.toInt();
    if( arguments.size() != 2 || !value.isDouble() || value.toDouble() != setting )
    {
        return { {}, "invalid_arguments", "Specify parameter and a 32-bit integer value." };
    }

    using Parameter = TimeStepControlToolBar::Parameter;
    Parameter parameter;
    if( parameterName == QStringLiteral( "min" ) ) parameter = Parameter::Min;
    else if( parameterName == QStringLiteral( "max" ) ) parameter = Parameter::Max;
    else if( parameterName == QStringLiteral( "step_interval" ) ) parameter = Parameter::StepInterval;
    else return { {}, "invalid_arguments", "parameter must be min, max, or step_interval." };

    using ApplyResult = TimeStepControlToolBar::ApplyResult;
    const auto applied = m_time_step_control_tool_bar->applyParameter( parameter, setting );
    if( applied == ApplyResult::InvalidValue )
    {
        return { {}, "invalid_arguments", "value is outside the allowed range for the requested parameter." };
    }
    if( applied == ApplyResult::RangeUnavailable )
    {
        return { {}, "time_step_range_unavailable", "No time step range is available for the registered objects." };
    }
    if( applied == ApplyResult::Disabled )
    {
        return { {}, "permission_denied", "The requested time step parameter is disabled for this client." };
    }
    return { { { QString::fromUtf8( Protocol::Key::McpChanged ), applied == ApplyResult::Changed } }, {}, {} };
}

// 指定された GUI ボタンを押し、切り替え結果を返すか、単発操作のデータ適用を待つ。
MainWindow::MCPCommandResult MainWindow::handleMCPOperatePlayBackControlToolBar( const QString& requestId, const QJsonObject& arguments )
{
    const auto buttonKey = QString::fromUtf8( Protocol::Key::McpButton );
    const auto name = arguments.value( buttonKey ).toString();
    auto* button = m_play_back_control_tool_bar->buttonForControl( name );
    if( !button )
    {
        return { {}, "invalid_arguments", "button must identify a time step control button." };
    }
    if( !button->isEnabled() )
    {
        return { {}, "button_disabled", "The requested time step control button is disabled." };
    }

    if( button->isCheckable() )
    {
        button->click();
        return { { { buttonKey, name }, { QString::fromUtf8( Protocol::Key::McpChecked ), button->isChecked() } }, {}, {} };
    }
    if( m_time_step_control_tool_bar->isDataRequestPending() )
    {
        return { {}, "data_request_in_progress", "Another time step data request is still in progress." };
    }

    // 先行するデータ要求がない状態で待機を登録し、クリック中の破棄通知も受け取る。
    m_mcp_play_back_control_request_id = requestId;
    m_mcp_play_back_control_button = name;
    m_mcp_play_back_control_timer.start();
    button->click();

    MCPCommandResult response;
    response.deferred = true;
    return response;
}

// 待機中の単発操作に、適用済みステップまたはエラーを一度だけ返す。
void MainWindow::finishMCPPlayBackControlToolBarOperation( QVariantMap result, const QString& code, const QString& message )
{
    if( !m_mcp_worker || m_mcp_play_back_control_request_id.isEmpty() ) return;

    m_mcp_play_back_control_timer.stop();
    const auto requestId = m_mcp_play_back_control_request_id;
    m_mcp_play_back_control_request_id.clear();
    if( code.isEmpty() )
    {
        result.insert( QString::fromUtf8( Protocol::Key::McpButton ), m_mcp_play_back_control_button );
    }
    m_mcp_play_back_control_button.clear();
    emit mcpCommandCompleted( requestId, result, code, message, {} );
}

// 任意の接続先 IP を検証し、要求 ID を保持して接続結果の通知を待つ。
MainWindow::MCPCommandResult MainWindow::handleMCPConnect( const QString& requestId, const QJsonObject& arguments )
{
    const auto ipAddress = arguments.value( QString::fromUtf8( Protocol::Key::McpIpAddress ) );
    if( !arguments.isEmpty() &&
        ( arguments.size() != 1 || !ipAddress.isString() || ipAddress.toString().isEmpty() ) )
    {
        return { {}, "invalid_arguments", "Connect accepts only an optional non-empty ip_address string." };
    }

    m_mcp_connection_request_id = requestId;
    m_communication->connectToServer( ipAddress.toString() );
    MCPCommandResult response;
    response.deferred = true;
    return response;
}

// 接続結果を元の MCP 要求に対応付けてワーカーへ返す。
void MainWindow::onMCPServerConnectionFinished( bool connected, const QString& code, const QString& message )
{
    if( !m_mcp_worker || m_mcp_connection_request_id.isEmpty() ) return;

    const QString requestId = m_mcp_connection_request_id;
    m_mcp_connection_request_id.clear();
    QVariantMap result;
    if( code.isEmpty() )
    {
        result.insert( QString::fromUtf8( Protocol::Key::McpConnected ), connected );
        if( !connected ) result.insert( QString::fromUtf8( Protocol::Key::McpConnectionReason ), message );
    }
    emit mcpCommandCompleted( requestId, result, code, code.isEmpty() ? QString{} : message, {} );
}

// MCP 引数を検証し、初回導通の結果を GUI から非同期で受け取る。
MainWindow::MCPCommandResult MainWindow::handleMCPInitialize( const QString& requestId, const QJsonObject& arguments )
{
    const auto modeValue = arguments.value( QString::fromUtf8( Protocol::Key::VizMode ) );
    const auto samplingValue = arguments.value( QString::fromUtf8( Protocol::Key::SamplingType ) );
    const auto volumePath = arguments.value( QString::fromUtf8( Protocol::Key::VolumeDataFilePath ) );
    const auto transferFunctionPath = arguments.value( QString::fromUtf8( Protocol::Key::TransferFunctionFilePath ) );
    const auto camConnectivityPath = arguments.value( QString::fromUtf8( Protocol::Key::CamConnectivityFilePath ) );
    const auto slacModePattern = arguments.value( QString::fromUtf8( Protocol::Key::SlacModeFilePattern ) );
    if( !volumePath.isUndefined() && ( !volumePath.isString() || volumePath.toString().trimmed().isEmpty() ) )
        return { {}, "invalid_arguments", "Specify a non-empty volume_data_file_path or omit it to use the Communication setting." };

    if( !transferFunctionPath.isUndefined() &&
        ( !transferFunctionPath.isString() || transferFunctionPath.toString().trimmed().isEmpty() ) )
        return { {}, "invalid_arguments", "Specify a non-empty transfer_function_file_path or omit it." };

    if( !camConnectivityPath.isUndefined() &&
        ( !camConnectivityPath.isString() || camConnectivityPath.toString().trimmed().isEmpty() ) )
        return { {}, "invalid_arguments", "Specify a non-empty cam_connectivity_file_path or omit it." };

    if( !slacModePattern.isUndefined() &&
        ( !slacModePattern.isString() || slacModePattern.toString().trimmed().isEmpty() ) )
        return { {}, "invalid_arguments", "Specify a non-empty slac_mode_file_pattern or omit it." };

    const int knownArguments = !volumePath.isUndefined() + !modeValue.isUndefined() + !samplingValue.isUndefined() +
                               !transferFunctionPath.isUndefined() + !camConnectivityPath.isUndefined() + !slacModePattern.isUndefined();
    if( arguments.size() != knownArguments )
        return { {}, "invalid_arguments", "Initialize received an unknown argument." };

    std::optional<Viz::Mode> mode;
    if( modeValue.toString() == QStringLiteral( "IS" ) ) mode = Viz::Mode::RemoteInSitu;
    else if( modeValue.toString() == QStringLiteral( "CS" ) ) mode = Viz::Mode::RemoteClientAndServer;
    else if( !modeValue.isUndefined() )
        return { {}, "invalid_arguments", "mode must be CS or IS." };

    std::optional<Communication::SamplingType> sampling;
    if( samplingValue.toString() == QStringLiteral( "Metropolis" ) ) sampling = Communication::SamplingType::Metropolis;
    else if( samplingValue.toString() == QStringLiteral( "Rejection" ) ) sampling = Communication::SamplingType::Rejection;
    else if( samplingValue.toString() == QStringLiteral( "Uniform" ) ) sampling = Communication::SamplingType::Uniform;
    else if( !samplingValue.isUndefined() )
        return { {}, "invalid_arguments", "sampling_type must be Uniform, Metropolis, or Rejection." };

    m_communication->initializeFromMCP( requestId, mode, sampling, volumePath.toString(),
                                       transferFunctionPath.toString(), camConnectivityPath.toString(), slacModePattern.toString() );
    MCPCommandResult response;
    response.deferred = true;
    return response;
}

// User ID を検証し、操作権限の移譲結果を Communication から受け取る。
MainWindow::MCPCommandResult MainWindow::handleMCPTransferOperator( const QString& requestId, const QJsonObject& arguments )
{
    const int userID = arguments.value( QString::fromUtf8( Protocol::Key::UserID ) ).toInt( -1 );
    if( userID < 0 ) return { {}, "invalid_arguments", "Specify a nonnegative integer User ID." };
    m_communication->transferOperator( userID, requestId );
    return { {}, {}, {}, {}, true };
}

// チャット送信を要求し、Chat Log への反映結果を Communication から受け取る。
MainWindow::MCPCommandResult MainWindow::handleMCPSendChat( const QString& requestId, const QJsonObject& arguments )
{
    const auto text = arguments.value( QString::fromUtf8( Protocol::Key::Text ) ).toString();
    if( text.trimmed().isEmpty() ) return { {}, "invalid_arguments", "Specify a nonempty chat message." };
    m_communication->sendChat( text, requestId );
    return { {}, {}, {}, {}, true };
}

// Chat Log に表示されたチャットと入退室通知を返す。
MainWindow::MCPCommandResult MainWindow::handleMCPGetChatLog( const QString&, const QJsonObject& )
{
    return { { { QString::fromUtf8( Protocol::Key::McpChatLog ), m_communication->chatLog() } }, {}, {} };
}

// 現在の視点の共有を要求し、共有一覧への反映結果を Communication から受け取る。
MainWindow::MCPCommandResult MainWindow::handleMCPAddShareView( const QString& requestId, const QJsonObject& )
{
    m_communication->shareView( requestId );
    return { {}, {}, {}, {}, true };
}

// Communication の共有一覧を表示順に返す。
MainWindow::MCPCommandResult MainWindow::handleMCPGetShareList( const QString&, const QJsonObject& )
{
    return { { { QString::fromUtf8( Protocol::Key::McpShareList ), m_communication->shareList() } }, {}, {} };
}

// 指定された共有視点を画面へ適用し、適用完了後の共有一覧を返す。
MainWindow::MCPCommandResult MainWindow::handleMCPApplyShareView( const QString&, const QJsonObject& arguments )
{
    const int userID = arguments.value( QString::fromUtf8( Protocol::Key::UserID ) ).toInt( -1 );
    if( userID < 0 ) return { {}, "invalid_arguments", "Specify a nonnegative integer User ID." };
    const auto result = m_communication->applyShareView( userID );
    if( result == Communication::ApplyShareViewResult::NotFound )
        return { {}, "share_view_not_found", "No shared view matches the specified User ID." };
    if( result == Communication::ApplyShareViewResult::Failed )
        return { {}, "communication_apply_failed", "The shared view could not be confirmed on the screen." };
    return { { { QString::fromUtf8( Protocol::Key::McpShareList ), m_communication->shareList() } }, {}, {} };
}

// 成功応答に対応する UUID と形式のアイテムを Object Editor で確認し、MCP 要求の結果を返す。
void MainWindow::onMCPInitializationFinished( const QString& requestId, const QString& pointObjectUuid,
                                              const QString& code, const QString& message )
{
    if( !m_mcp_worker ) return;
    if( !code.isEmpty() )
    {
        emit mcpCommandCompleted( requestId, {}, code, message, {} );
        return;
    }

    // サーバは同じテキスト WebSocket で登録通知を成功応答より先に送り、登録は GUI スレッドで行われる。
    for( const auto& item : m_object_editor->mcpObjects() )
    {
        const auto object = item.toMap();
        if( object.value( "uuid" ).toString() != pointObjectUuid ) continue;
        const auto format = object.value( "format" ).toInt();
        if( format == ObjectInfoExtractor::Format::ClientServerPointObject ||
            format == ObjectInfoExtractor::Format::InsituServerPointObject )
        {
            const QVariantMap result{
                { QString::fromUtf8( Protocol::Key::McpServerPointObjectRegistered ), true },
                { QString::fromUtf8( Protocol::Key::UUID ), pointObjectUuid }
            };
            emit mcpCommandCompleted( requestId, result, {}, {}, {} );
            return;
        }
    }
    emit mcpCommandCompleted( requestId, {}, "point_object_not_registered",
                              "The server reported success, but Object Editor has no matching Server Point Object.", {} );
}

// 切断結果を通知で受け取るため、元の MCP 要求 ID を保持して切断を開始する。
MainWindow::MCPCommandResult MainWindow::handleMCPDisconnect( const QString& requestId, const QJsonObject& )
{
    m_mcp_disconnection_request_id = requestId;
    m_communication->disconnectFromServer();
    MCPCommandResult response;
    response.deferred = true;
    return response;
}

// 切断完了またはエラーを元の MCP 要求 ID とともにワーカーへ返す。
void MainWindow::onMCPServerDisconnectionFinished( const QString& code, const QString& message )
{
    if( !m_mcp_worker || m_mcp_disconnection_request_id.isEmpty() ) return;

    const QString requestId = m_mcp_disconnection_request_id;
    m_mcp_disconnection_request_id.clear();
    QVariantMap result;
    if( code.isEmpty() ) result.insert( QString::fromUtf8( Protocol::Key::McpDisconnected ), true );
    emit mcpCommandCompleted( requestId, result, code, message, {} );
}
#endif

void MainWindow::stopMCP()
{
    if( !m_mcp_thread || !m_mcp_worker ) return;
    disconnect( m_mcp_worker, nullptr, this, nullptr );
    if( m_mcp_thread->isRunning() )
    {
        QMetaObject::invokeMethod( m_mcp_worker, "stop", Qt::BlockingQueuedConnection );
        m_mcp_thread->quit();
        m_mcp_thread->wait();
    }
    m_mcp_worker = nullptr;
#ifndef OPENXR_SCREEN
    m_mcp_connection_request_id.clear();
    m_mcp_disconnection_request_id.clear();
    m_mcp_play_back_control_timer.stop();
    m_mcp_play_back_control_request_id.clear();
    m_mcp_play_back_control_button.clear();
    m_mcp_glyph_timer.stop();
    m_mcp_glyph_request_id.clear();
    m_object_editor->cancelGlyphRefresh( m_mcp_glyph_refresh_id );
    m_mcp_glyph_refresh_id.clear();
    m_mcp_glyph_time_step = -1;
    m_mcp_glyph_applied = {};
    m_glyph_editor->cancelMCPApply( true );
#endif
}

void MainWindow::onUpdateFocus( kvs::Vec3 resultMinObjectCoords, kvs::Vec3 resultMaxObjectCoords )
{
    if( m_dummy_object )
    {
        m_dummy_object->setMinMaxObjectCoords( resultMinObjectCoords, resultMaxObjectCoords );
        m_dummy_object->setMinMaxExternalCoords( resultMinObjectCoords, resultMaxObjectCoords );
    }
}

void MainWindow::onUpdateStatusBarMessage( const QString& message )
{
    ui->statusBar->showMessage( message, 5000 );
}

void MainWindow::onUpdateServerState( bool serverState )
{
    if( m_play_back_control_tool_bar ) { m_play_back_control_tool_bar->reset(); }
    if( m_time_step_control_tool_bar ) { m_time_step_control_tool_bar->reset(); }
    if( m_glyph_editor )               { m_glyph_editor->reset(); }
    if( m_object_editor )              { m_object_editor->reset(); }
    if( m_plot_over_line_editor )
    {
        m_plot_over_line_editor_action->setEnabled( serverState );
        m_plot_over_line_editor->reset();
    }
    if( m_plot_over_time_editor )
    {
        m_plot_over_time_editor_action->setEnabled( serverState );
        m_plot_over_time_editor->reset();
    }
    if ( m_ensemble_transfer_function_editor )
    {
        m_ensemble_transfer_function_editor_action->setEnabled( serverState );
        m_ensemble_transfer_function_editor->reset();
    }
    if ( m_transfer_function_editor )
    {
        m_transfer_function_editor_action->setEnabled( serverState );
        m_transfer_function_editor->reset();
    }

    if( serverState ) { return; }

    // NOTE:以下切断時のみ
    if( m_glyph_editor )
    {
        m_glyph_editor_action->setEnabled( false );
        m_glyph_editor->close();
    }
    if( m_plot_over_line_editor )    { m_plot_over_line_editor->close(); }
    if( m_plot_over_time_editor )    { m_plot_over_time_editor->close(); }
    if( m_ensemble_transfer_function_editor ) { m_ensemble_transfer_function_editor->close(); }
    if( m_transfer_function_editor ) { m_transfer_function_editor->close(); }
}

void MainWindow::onUpdateNumberOfVector( const int numberOfVector )
{
    if( m_glyph_editor )
    {
        // NOTE:GlyphEditorは成分数3以上でないといけない
        if( numberOfVector >= 3 )
        {
            m_glyph_editor->onUpdateNumberOfVector( numberOfVector );
            m_glyph_editor_action->setEnabled( true );
        }
        else
        {
            m_glyph_editor->onUpdateNumberOfVector( numberOfVector );
            m_glyph_editor_action->setEnabled( false );
        }
    }

    if( m_plot_over_line_editor )
    {
        m_plot_over_line_editor->onUpdateNumberOfVector( numberOfVector );
    }

    if( m_plot_over_time_editor )
    {
        m_plot_over_time_editor->onUpdateNumberOfVector( numberOfVector );
    }

    if( m_transfer_function_editor )
    {
        // 変数の式に書ける成分（q1〜qN）を確かめるために使う。
        m_transfer_function_editor->onUpdateNumberOfVector( numberOfVector );
    }
}

void MainWindow::onUpdateIsEnsemble( bool isEnsemble )
{
    if( m_ensemble_transfer_function_editor_action )
    {
        m_ensemble_transfer_function_editor_action->setEnabled( isEnsemble );
    }
    if( m_transfer_function_editor_action )
    {
        m_transfer_function_editor_action->setEnabled( !isEnsemble );
    }
    if( m_color_map_bar_selector_tool_bar )
    {
        m_color_map_bar_selector_tool_bar->setMode(
            isEnsemble
                ? ColorMapSelectorToolBar::Mode::EnsembleTransferFunction
                : ColorMapSelectorToolBar::Mode::TransferFunction );
    }
    if( isEnsemble )
    {
        if( m_ensemble_transfer_function_editor )
        {
            m_ensemble_transfer_function_editor->emitLegendTransferFunctionUpdate();
        }
    }
    else
    {
        if( m_transfer_function_editor )
        {
            m_transfer_function_editor->emitLegendTransferFunctionUpdate();
        }
    }
}

void MainWindow::initializeToolBar()
{
    if( m_color_map_bar_selector_tool_bar )
    {
        m_color_map_bar_selector_tool_bar->setColorMapBar( m_color_map_bar );
    }

    if( m_play_back_control_tool_bar && m_time_step_control_tool_bar )
    {
        connect( m_play_back_control_tool_bar, &PlayBackControlToolBar::first   , m_time_step_control_tool_bar, &TimeStepControlToolBar::onFirst );
        connect( m_play_back_control_tool_bar, &PlayBackControlToolBar::previous, m_time_step_control_tool_bar, &TimeStepControlToolBar::onPrevious );
        connect( m_play_back_control_tool_bar, &PlayBackControlToolBar::reverse , m_time_step_control_tool_bar, &TimeStepControlToolBar::onReverse );
        connect( m_play_back_control_tool_bar, &PlayBackControlToolBar::play    , m_time_step_control_tool_bar, &TimeStepControlToolBar::onPlay );
        connect( m_play_back_control_tool_bar, &PlayBackControlToolBar::next    , m_time_step_control_tool_bar, &TimeStepControlToolBar::onNext );
        connect( m_play_back_control_tool_bar, &PlayBackControlToolBar::last    , m_time_step_control_tool_bar, &TimeStepControlToolBar::onLast );
        connect( m_play_back_control_tool_bar, &PlayBackControlToolBar::keepLast, m_time_step_control_tool_bar, &TimeStepControlToolBar::onKeepLast );
        connect( m_play_back_control_tool_bar, &PlayBackControlToolBar::jump    , m_time_step_control_tool_bar, &TimeStepControlToolBar::onJump );
        connect( m_play_back_control_tool_bar, &PlayBackControlToolBar::loop    , m_time_step_control_tool_bar, &TimeStepControlToolBar::onLoop );
    }

    if( m_time_step_control_tool_bar )
    {
        connect( m_time_step_control_tool_bar, &TimeStepControlToolBar::requestDataAt       , m_object_editor             , &ObjectEditor::onRequestDataAt );
        connect( m_time_step_control_tool_bar, &TimeStepControlToolBar::requestGlyphDataAt, m_object_editor, &ObjectEditor::onRequestDataAtWithId );
        connect( m_time_step_control_tool_bar, &TimeStepControlToolBar::dataRequestCompleted, m_play_back_control_tool_bar, &PlayBackControlToolBar::onDataRequestCompleted );
        connect( m_time_step_control_tool_bar, &TimeStepControlToolBar::dataRequestCompleted, m_total_particles_tool_bar  , &TotalParticlesToolBar::onUpdateTotalParticles );
        connect( m_time_step_control_tool_bar, &TimeStepControlToolBar::dataRequestCompleted, m_preference                , &Preference::onDataRequestCompleted );
    }

    if( m_play_back_control_tool_bar )
    {
        this->addToolBar( Qt::TopToolBarArea, m_play_back_control_tool_bar );
    }
    if( m_time_step_control_tool_bar )
    {
        this->addToolBarBreak( Qt::TopToolBarArea );
        this->addToolBar( Qt::TopToolBarArea, m_time_step_control_tool_bar );
    }
    if( m_total_particles_tool_bar )
    {
        this->addToolBarBreak( Qt::TopToolBarArea );
        this->addToolBar( Qt::TopToolBarArea, m_total_particles_tool_bar );
    }
    if( m_color_map_bar_selector_tool_bar )
    {
        this->addToolBar( Qt::TopToolBarArea, m_color_map_bar_selector_tool_bar );
    }
}

void MainWindow::initializeMenuBar()
{
    if( m_animation_control )
    {
        m_animation_control_action = new QAction( tr( "Animation Control" ), this );
        connect( m_animation_control_action, &QAction::triggered, this, &MainWindow::onAnimationControl );
    }
    if( m_communication )
    {
        m_communication_action = new QAction( tr( "Communication" ), this );
        connect( m_communication_action, &QAction::triggered, this, &MainWindow::onCommunication );
    }
    if( m_glyph_editor )
    {
        m_glyph_editor_action = new QAction( tr( "Glyph Editor" ), this );
        m_glyph_editor_action->setEnabled( false ); // NOTE:サーバ接続前は無効
        connect( m_glyph_editor_action, &QAction::triggered, this, &MainWindow::onGlyphEditor );
    }
    if( m_object_editor )
    {
        m_object_editor_action = new QAction( tr( "Object Editor" ), this );
        connect( m_object_editor_action, &QAction::triggered, this, &MainWindow::onObjectEditor );
    }
    if( m_plot_over_line_editor )
    {
        m_plot_over_line_editor_action = new QAction( tr( "Plot Over Line Editor" ), this );
        m_plot_over_line_editor_action->setEnabled( false ); // NOTE:サーバ接続前は無効
        connect( m_plot_over_line_editor_action, &QAction::triggered, this, &MainWindow::onPlotOverLineEditor );
    }
    if( m_plot_over_time_editor )
    {
        m_plot_over_time_editor_action = new QAction( tr( "Plot Over Time Editor" ), this );
        m_plot_over_time_editor_action->setEnabled( false ); // NOTE:サーバ接続前は無効
        connect( m_plot_over_time_editor_action, &QAction::triggered, this, &MainWindow::onPlotOverTimeEditor );
    }
    if( m_point_size_control )
    {
        m_point_size_control_action = new QAction( tr( "Point Size Control" ), this );
        connect( m_point_size_control_action, &QAction::triggered, this, &MainWindow::onPointSizeControl );
    }
    if( m_preference )
    {
        m_preference_action = new QAction( tr( "Preference" ), this );
        connect( m_preference_action, &QAction::triggered, this, &MainWindow::onPreference );
        ui->menuPBVRClient->addAction( m_preference_action );
    }
    if( m_repetition_level_control )
    {
        m_repetition_level_control_action = new QAction( tr( "Repetition Level Control" ), this );
        connect( m_repetition_level_control_action, &QAction::triggered, this, &MainWindow::onRepetitionLevelControl );
    }
    if( m_shading_control )
    {
        m_shading_control_action = new QAction( tr( "Shading Control" ), this );
        connect( m_shading_control_action, &QAction::triggered, this, &MainWindow::onShadingControl );
    }
    if( m_ensemble_transfer_function_editor )
    {
        m_ensemble_transfer_function_editor_action = new QAction( tr( "Ensemble Transfer Function Editor" ), this );
        m_ensemble_transfer_function_editor_action->setEnabled( false );
        connect( m_ensemble_transfer_function_editor_action, &QAction::triggered, this, &MainWindow::onEnsembleTransferFunctionEditor );
    }
    if( m_transfer_function_editor )
    {
        m_transfer_function_editor_action = new QAction( tr( "Transfer Function Editor" ), this );
        m_transfer_function_editor_action->setEnabled( false ); // NOTE:サーバ接続前は無効
        connect( m_transfer_function_editor_action, &QAction::triggered, this, &MainWindow::onTransferFunctionEditor );
    }
    if( m_volume_transform )
    {
        m_volume_transform_action = new QAction( tr( "Volume Transform" ), this );
        connect( m_volume_transform_action, &QAction::triggered, this, &MainWindow::onVolumeTransform );
    }

    auto add = [&]( QMenu* menu, QAction* action )
    {
        if( action ) { menu->addAction( action ); }
    };

    add( ui->menuTools, m_communication_action );
    if( m_communication_action && (
            m_animation_control_action        ||
            m_glyph_editor_action             ||
            m_object_editor_action            ||
            m_plot_over_line_editor_action    ||
            m_plot_over_time_editor_action    ||
            m_point_size_control_action       ||
            m_repetition_level_control_action ||
            m_shading_control_action          ||
            m_ensemble_transfer_function_editor_action ||
            m_transfer_function_editor_action ||
            m_volume_transform_action ) )
    {
        ui->menuTools->addSeparator();
    }
    add( ui->menuTools, m_animation_control_action );
    add( ui->menuTools, m_glyph_editor_action );
    add( ui->menuTools, m_object_editor_action );
    add( ui->menuTools, m_plot_over_line_editor_action );
    add( ui->menuTools, m_plot_over_time_editor_action );
    add( ui->menuTools, m_point_size_control_action );
    add( ui->menuTools, m_repetition_level_control_action );
    add( ui->menuTools, m_shading_control_action );
    add( ui->menuTools, m_ensemble_transfer_function_editor_action );
    add( ui->menuTools, m_transfer_function_editor_action );
    add( ui->menuTools, m_volume_transform_action );
}


void MainWindow::initializeAnimationControl()
{
    if( m_animation_control )
    {
        m_animation_control->adjustSize();
        m_animation_control->close();
        addDockWidget( Qt::RightDockWidgetArea, m_animation_control );
    }
}

void MainWindow::initializeCommunication()
{
    if( m_communication )
    {
        m_communication->adjustSize();
        addDockWidget( Qt::RightDockWidgetArea, m_communication );

        connect( m_communication, &Communication::updateStatusBarMessage, this, &MainWindow::onUpdateStatusBarMessage );

        connect( m_communication, &Communication::updateServerState, this, &MainWindow::onUpdateServerState );

        connect( m_communication, &Communication::updateOperatorState, m_play_back_control_tool_bar, &PlayBackControlToolBar::onOperatorStateUpdate );
        connect( m_communication, &Communication::updateOperatorState, m_time_step_control_tool_bar, &TimeStepControlToolBar::onOperatorStateUpdate );
        connect( m_communication, &Communication::updateOperatorState, m_glyph_editor              , &GlyphEditor           ::onOperatorStateUpdate );
        connect( m_communication, &Communication::updateOperatorState, m_object_editor             , &ObjectEditor          ::onOperatorStateUpdate );
        connect( m_communication, &Communication::updateOperatorState, m_plot_over_line_editor     , &PlotOverLineEditor    ::onOperatorStateUpdate );
        connect( m_communication, &Communication::updateOperatorState, m_plot_over_time_editor     , &PlotOverTimeEditor    ::onOperatorStateUpdate );
        connect( m_communication, &Communication::updateOperatorState, m_transfer_function_editor  , &TransferFunctionEditor::onOperatorStateUpdate );
        connect( m_communication, &Communication::updateOperatorState, m_repetition_level_control  , &RepetitionLevelControl::onOperatorStateUpdate );

        // NOTE:バイナリソケット用
        connect( m_communication, &Communication::unpack, m_object_editor, &ObjectEditor::onUnpack );
        connect( m_communication, &Communication::glyphRefreshData, m_object_editor, &ObjectEditor::onGlyphRefreshData );
        connect( m_communication, &Communication::glyphRefreshFailed, m_object_editor, &ObjectEditor::onGlyphRefreshFailed );

        // NOTE:テキストソケット用        
        connect( m_communication, &Communication::receiveTimeStepControlParameter , m_time_step_control_tool_bar, &TimeStepControlToolBar::onReceiveTimeStepControlParameter );
        connect( m_communication, &Communication::receiveGlyphParameter           , m_glyph_editor              , &GlyphEditor           ::onReceiveGlyphParameter );
        connect( m_communication, &Communication::receiveObjectInfoParameter      , m_object_editor             , &ObjectEditor          ::onReceiveObjectInfoParameter );
        connect( m_communication, &Communication::receivePlotOverLineParameter    , m_plot_over_line_editor     , &PlotOverLineEditor    ::onReceivePlotOverLineParameter );
        connect( m_communication, &Communication::receivePlotOverTimeParameter, this,
            [this](const QJsonObject& payload) {
                // A reconnect can restore POT before a new Initialize event.
                if (payload.contains(QString::fromUtf8(Protocol::Key::AppliedObservation)))
                    m_plot_over_time_editor_action->setEnabled(true);
                m_plot_over_time_editor->onReceivePlotOverTimeParameter(payload);
            });
        connect( m_communication, &Communication::receiveTransferFunctionParameter, m_transfer_function_editor  , &TransferFunctionEditor::onReceiveTransferFunctionParameter );
        connect( m_communication, &Communication::receiveEnsembleStatisticsParameter, m_ensemble_transfer_function_editor, &EnsembleTransferFunctionEditor::onReceiveEnsembleStatisticsParameter );
        connect( m_communication, &Communication::receiveRepetitionLevelParameter , m_repetition_level_control  , &RepetitionLevelControl::onReceiveRepetitionLevelParameter );

        connect( m_communication, &Communication::receiveRequestDataAtTransferFunctionParameter, m_transfer_function_editor, &TransferFunctionEditor::onReceiveRequestDataAtTransferFunctionParameter );
        connect( m_communication, &Communication::receiveRequestDataAtEnsembleStatisticsParameter, m_ensemble_transfer_function_editor, &EnsembleTransferFunctionEditor::onReceiveRequestDataAtEnsembleStatisticsParameter );

        connect( m_communication, &Communication::receiveSelectedFile, m_object_editor, &ObjectEditor::onReceiveSelectedFile );
        connect( m_communication, &Communication::receiveObjectDelete, m_object_editor, &ObjectEditor::onReceiveObjectDelete );

        connect( m_communication, &Communication::updateObjectLatestTimeStep, m_object_editor, &ObjectEditor::onUpdateObjectLatestTimeStep );
    }
}

void MainWindow::initializeGlyphEditor()
{
    if( m_glyph_editor )
    {
        connect( m_glyph_editor, &GlyphEditor::glyphParameterUpdate, m_object_editor, &ObjectEditor::onGlyphParameterUpdate );
    }
}

void MainWindow::initializeObjectEditor()
{
    if( m_object_editor )
    {
        m_object_editor->adjustSize();
        addDockWidget( Qt::LeftDockWidgetArea, m_object_editor );

        connect( m_object_editor, &ObjectEditor::updateStatusBarMessage, this, &MainWindow::onUpdateStatusBarMessage );

        connect( m_object_editor, &ObjectEditor::updateNumberOfVector, this, &MainWindow::onUpdateNumberOfVector );
        connect( m_object_editor, &ObjectEditor::updateIsEnsemble, this, &MainWindow::onUpdateIsEnsemble );

        connect( m_object_editor, &ObjectEditor::updateTotalTimeStepRange, m_time_step_control_tool_bar, &TimeStepControlToolBar::onUpdateTotalTimeStepRange );

        connect( m_object_editor, &ObjectEditor::updateFocus             , this                        , &MainWindow::onUpdateFocus );
        connect( m_object_editor, &ObjectEditor::updateFocus             , m_communication             , &Communication::onUpdateFocus );
        connect( m_object_editor, &ObjectEditor::updateFocus             , m_plot_over_line_editor     , &PlotOverLineEditor::onUpdateFocus );
        connect( m_object_editor, &ObjectEditor::updateFocus             , m_plot_over_time_editor     , &PlotOverTimeEditor::onUpdateFocus );

        connect( m_object_editor, &ObjectEditor::updateTranslation       , m_plot_over_line_editor     , &PlotOverLineEditor::onUpdateTranslation );
        connect( m_object_editor, &ObjectEditor::updateTranslation       , m_plot_over_time_editor     , &PlotOverTimeEditor::onUpdateTranslation );

        connect( m_object_editor, &ObjectEditor::shading, m_shading_control, &ShadingControl::onShading );

        connect( m_object_editor, &ObjectEditor::dataRequestCompleted    , m_time_step_control_tool_bar, &TimeStepControlToolBar::onDataRequestCompleted );
        connect( m_object_editor, &ObjectEditor::allDataRemoved, m_time_step_control_tool_bar, &TimeStepControlToolBar::onAllDataRemoved );
        connect( m_object_editor, &ObjectEditor::allDataRemoved, m_total_particles_tool_bar, &TotalParticlesToolBar::reset );
        connect( m_object_editor, &ObjectEditor::dataRequestDiscarded, m_time_step_control_tool_bar, &TimeStepControlToolBar::onDataRequestDiscarded );
        connect( m_object_editor, &ObjectEditor::dataRequestDiscarded, m_play_back_control_tool_bar, &PlayBackControlToolBar::onDataRequestCompleted );
    }
}

void MainWindow::initializePlotOverLineEditor()
{
    if( m_plot_over_line_editor )
    {
        m_plot_over_line_editor->adjustSize();
        m_plot_over_line_editor->close();
        addDockWidget( Qt::LeftDockWidgetArea, m_plot_over_line_editor );
    }
}

void MainWindow::initializePlotOverTimeEditor()
{
    if( m_plot_over_time_editor )
    {
        m_plot_over_time_editor->adjustSize();
        m_plot_over_time_editor->close();
        addDockWidget( Qt::LeftDockWidgetArea, m_plot_over_time_editor );
        connect( m_plot_over_time_editor, &PlotOverTimeEditor::updateStatusBarMessage,
                 this, &MainWindow::onUpdateStatusBarMessage );
    }
}

void MainWindow::initializePointSizeControl()
{
    if( m_point_size_control )
    {
        m_point_size_control->adjustSize();
        m_point_size_control->close();
        addDockWidget( Qt::LeftDockWidgetArea, m_point_size_control );
    }
}

void MainWindow::initializePreference()
{
    if( m_preference )
    {
        m_preference->adjustSize();
        m_preference->setScreen( m_screen );
        m_preference->setCompositor( m_compositor );
        m_preference->setColorMapBar( m_color_map_bar );
        m_preference->setOrientationAxis( m_orientation_axis );
        m_preference->setFpsLabel( m_fps_label );
        m_preference->setTimeStepLabel( m_time_step_label );
    }
}

void MainWindow::initializeRepetitionLevelControl()
{
    if( m_repetition_level_control )
    {
        m_repetition_level_control->adjustSize();
        m_repetition_level_control->close();
        addDockWidget( Qt::LeftDockWidgetArea, m_repetition_level_control );

        connect( m_repetition_level_control, &RepetitionLevelControl::shading, m_shading_control, &ShadingControl::onShading );

        emit updateInitialRepetitionLevel();
    }
}

void MainWindow::initializeShadingControl()
{
    if( m_shading_control )
    {
        m_shading_control->adjustSize();
        m_shading_control->close();
        addDockWidget( Qt::LeftDockWidgetArea, m_shading_control );
    }
}

void MainWindow::initializeEnsembleTransferFunctionEditor()
{
    if( m_ensemble_transfer_function_editor )
    {
        m_ensemble_transfer_function_editor->adjustSize();
        m_ensemble_transfer_function_editor->close();
        if( m_object_editor )
        {
            m_object_editor->setEnsembleTransferFunctionEditor( m_ensemble_transfer_function_editor );
        }
        connect(
            m_ensemble_transfer_function_editor,
            &EnsembleTransferFunctionEditor::updateLegendTransferFunction,
            m_color_map_bar_selector_tool_bar,
            &ColorMapSelectorToolBar::onEnsembleTransferFunctionUpdate );
    }
}

void MainWindow::initializeTransferFunctionEditor()
{
    if( m_transfer_function_editor )
    {

        m_transfer_function_editor->adjustSize();

        connect( m_transfer_function_editor, &TransferFunctionEditor::transferFunctionUpdate, m_object_editor, &ObjectEditor::onTransferFunctionUpdate );
        connect( m_transfer_function_editor, &TransferFunctionEditor::updateLastSentTransferFunction, m_color_map_bar_selector_tool_bar, &ColorMapSelectorToolBar::onTransferFunctionUpdate );
    }
}

void MainWindow::initializeVolumeTransform()
{
    if( m_volume_transform )
    {
        m_volume_transform->adjustSize();
        m_volume_transform->close();
        addDockWidget( Qt::LeftDockWidgetArea, m_volume_transform );

        connect( m_volume_transform, &VolumeTransform::updateTranslation, m_plot_over_line_editor, &PlotOverLineEditor::onUpdateTranslation );
        connect( m_volume_transform, &VolumeTransform::updateTranslation, m_plot_over_time_editor, &PlotOverTimeEditor::onUpdateTranslation );
    }
}

void MainWindow::initializeShaderAndFonts()
{
    const QString applicationDirPath = QCoreApplication::applicationDirPath();

    const QString shaderDIR = QDir( applicationDirPath ).filePath( "Shader" );
    kvs::ShaderSource::AddSearchPath( shaderDIR.toUtf8().constData() );

    const QString fontDIR = QDir( applicationDirPath ).filePath("Font/");

    struct FontInfo
    {
        const char* name;
        const char* file;
    };

    FontInfo fonts[] = {
        { "SansRegular",      "NotoSans-Regular.ttf" },
        { "SansItalic",       "NotoSans-Italic.ttf" },
        { "SansBold",         "NotoSans-Bold.ttf" },
        { "SansBoldItalic",   "NotoSans-BoldItalic.ttf" },
        { "SerifRegular",     "NotoSerif-Regular.ttf" },
        { "SerifItalic",      "NotoSerif-Italic.ttf" },
        { "SerifBold",        "NotoSerif-Bold.ttf" },
        { "SerifBoldItalic",  "NotoSerif-BoldItalic.ttf" },
        { "Icon",             "entypo.ttf" }
    };

    for( const auto& f : fonts )
    {
        QString fullPath = fontDIR + f.file;
        m_screen->paintDevice()->textEngine()->addFont( f.name, fullPath.toUtf8().constData() );
    }
}

void MainWindow::onLoad()
{
    QString fileName = QFileDialog::getOpenFileName( this, tr( "Load File" ), QString(), tr( "JSON Files (*.json);;All Files (*)" ) );
    emit load( fileName );
}

void MainWindow::onSave()
{
    QString fileName = QFileDialog::getOpenFileName( this, tr( "Load File" ), QString(), tr( "JSON Files (*.json);;All Files (*)" ) );
    emit save( fileName );
}
