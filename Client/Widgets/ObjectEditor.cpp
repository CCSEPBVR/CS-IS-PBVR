#include "ObjectEditor.h"
#include "ui_ObjectEditor.h"
#include "EnsembleTransferFunctionEditor.h"

#include <QDebug>
#include "../MCP/MCPState.h"
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QPair>
#include <QPersistentModelIndex>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <exception>
#include <limits>
#include <optional>

QVariantList ObjectEditor::mcpObjects() const
{
    Q_ASSERT( QThread::currentThread() == thread() );
    QVariantList result;
    for( int row = 0; row < m_model->rowCount(); ++row )
    {
        const auto* item = m_model->item( row, 0 );
        if( !item ) continue;
        const auto value = item->data( Qt::UserRole );
        if( !value.canConvert<ObjectInfoExtractor::ObjectInfo>() ) continue;
        const auto info = value.value<ObjectInfoExtractor::ObjectInfo>();
        // Read the registered scene object, not info.object (which can be pending
        // replacement data). Dummy and overlays are not ObjectEditor datasets.
        auto* object = info.objectID.first < 0 ? nullptr :
            m_screen->scene()->objectManager()->object( info.objectID.first );
        result.append( QVariantMap{
            { "uuid", QString::fromStdString( info.uuid ) },
            { "name", QString::fromStdString( info.name ) },
            { "format", int( info.format ) },
            { "format_name", QString::fromStdString( ObjectInfoExtractor::formatToString( info.format ) ) },
            { "loaded", object != nullptr },
            { "visible", object && object->isVisible() },
            { "display_enabled", info.isDisplay },
            { "keep_initial", info.isKeepInitial },
            { "keep_final", info.isKeepFinal },
            { "focus", info.isFocus },
            { "object_id", object ? QVariant( info.objectID.first ) : QVariant() },
            { "current_time_step", object && m_registered_time_steps.value( info.objectID.first, -1 ) >= 0 ?
                  QVariant( m_registered_time_steps.value( info.objectID.first ) ) : QVariant() },
            { "time_step_min", info.timeStep.first < 0 ? QVariant() : QVariant( info.timeStep.first ) },
            { "time_step_max", info.timeStep.second < 0 ? QVariant() : QVariant( info.timeStep.second ) },
            { "xform", object ? QVariant( MCPState::matrix( object->xform().toMatrix() ) ) : QVariant() },
            { "min_object_coord", object && object->hasMinMaxObjectCoords() ?
                  QVariant( MCPState::vector( object->minObjectCoord() ) ) : QVariant() },
            { "max_object_coord", object && object->hasMinMaxObjectCoords() ?
                  QVariant( MCPState::vector( object->maxObjectCoord() ) ) : QVariant() },
            { "min_external_coord", object && object->hasMinMaxExternalCoords() ?
                  QVariant( MCPState::vector( object->minExternalCoord() ) ) : QVariant() },
            { "max_external_coord", object && object->hasMinMaxExternalCoords() ?
                  QVariant( MCPState::vector( object->maxExternalCoord() ) ) : QVariant() }
        } );
    }
    return result;
}

namespace
{
struct FocusBounds
{
    kvs::Vec3 min = kvs::Vec3::Constant( std::numeric_limits<float>::max() );
    kvs::Vec3 max = kvs::Vec3::Constant( std::numeric_limits<float>::lowest() );
    bool hasFocusedObject = false;

    // フォーカス対象の座標範囲を集計する。
    void include( const ObjectInfoExtractor::ObjectInfo& info )
    {
        if( !info.isFocus ) return;

        for( std::size_t axis = 0; axis < 3; ++axis )
        {
            min[axis] = std::min( min[axis], info.minObjectCoord[axis] );
            max[axis] = std::max( max[axis], info.maxObjectCoord[axis] );
        }
        hasFocusedObject = true;
    }
};

bool IsHybridServerManagedFormat( const ObjectInfoExtractor::Format format )
{
    return format == ObjectInfoExtractor::Format::ClientServerPointObject ||
           format == ObjectInfoExtractor::Format::InsituServerPointObject ||
           format == ObjectInfoExtractor::Format::ServerGlyphObject;
}

bool IsServerManagedObject( const Viz::Mode mode, const ObjectInfoExtractor::Format format )
{
    switch( mode )
    {
    case Viz::Mode::Local:
        return false;
    case Viz::Mode::LocalClientAndServer:
        return IsHybridServerManagedFormat( format );
    case Viz::Mode::RemoteClientAndServer:
    case Viz::Mode::RemoteInSitu:
        return true;
    default:
        return false;
    }
}

// 色と不透明度を一括設定できるポリゴン形式かを返す。
bool SupportsPolygonAppearance( const ObjectInfoExtractor::Format format )
{
    return format == ObjectInfoExtractor::PolygonObjectKVSML || format == ObjectInfoExtractor::PolygonObjectSTL;
}

// ポリゴン全体に指定の単色 RGB が設定されているかを返す。
bool HasPolygonColor( const kvs::PolygonObject& polygon, const kvs::RGBColor& color )
{
    return polygon.colorType() == kvs::PolygonObject::PolygonColor &&
           polygon.colors().size() == 3 && polygon.color() == color;
}

// ポリゴン全体の不透明度が指定の描画用 8 ビット値と一致するかを返す。
bool HasPolygonOpacity( const kvs::PolygonObject& polygon, const kvs::UInt8 opacity )
{
    return polygon.numberOfOpacities() == 1 && polygon.opacity() == opacity;
}

// 表示対象のタイムステップを返す。表示範囲外で端点を保持しない場合は -1 を返す。
int ObjectDisplayTimeStep( const ObjectInfoExtractor::ObjectInfo& info, const int requestTimeStep )
{
    if( requestTimeStep >= info.timeStep.first && requestTimeStep <= info.timeStep.second ) return requestTimeStep;
    if( requestTimeStep > info.timeStep.second && info.isKeepFinal ) return info.timeStep.second;
    if( requestTimeStep < info.timeStep.first && info.isKeepInitial ) return info.timeStep.first;
    return -1;
}

// 適用済みの表示設定と表示列のチェック状態をそろえる。
void SetObjectDisplay( ObjectInfoExtractor::ObjectInfo& info, QStandardItem& displayItem, const bool display )
{
    info.tmpIsDisplay = display;
    info.isDisplay = display;
    displayItem.setCheckState( display ? Qt::Checked : Qt::Unchecked );
}

// 適用済みの Keep Initial 設定とチェック状態をそろえる。
void SetObjectKeepInitial( ObjectInfoExtractor::ObjectInfo& info, QStandardItem& keepInitialItem, const bool keepInitial )
{
    info.tmpIsKeepInitial = keepInitial;
    info.isKeepInitial = keepInitial;
    keepInitialItem.setCheckState( keepInitial ? Qt::Checked : Qt::Unchecked );
}

// 適用済みの Keep Final 設定とチェック状態をそろえる。
void SetObjectKeepFinal( ObjectInfoExtractor::ObjectInfo& info, QStandardItem& keepFinalItem, const bool keepFinal )
{
    info.tmpIsKeepFinal = keepFinal;
    info.isKeepFinal = keepFinal;
    keepFinalItem.setCheckState( keepFinal ? Qt::Checked : Qt::Unchecked );
}
}

// FIXME:エクスポート機能が未実装です
ObjectEditor::ObjectEditor( kvs::qt::jaea::Screen* screen, WebSocketPair* websockets, Viz::Mode* vizMode, QWidget *parent )
    : QDockWidget( parent )
    , ui( new Ui::ObjectEditor )
    , m_screen( screen )
    , m_web_sockets( websockets )
    , m_viz_mode( vizMode )
    , m_model( new QStandardItemModel( this ) )
{
    ui->setupUi( this );

    m_mcp_object_load_timer.setSingleShot( true );
    m_mcp_object_load_timer.setInterval( 110000 );
    connect( &m_mcp_object_load_timer, &QTimer::timeout, this, [this]() {
        finishMCPObjectLoad( "object_load_timeout", "Timed out waiting for the server to register the object." );
    } );
    m_mcp_object_delete_timer.setSingleShot( true );
    m_mcp_object_delete_timer.setInterval( 110000 );
    connect( &m_mcp_object_delete_timer, &QTimer::timeout, this, [this]() {
        finishMCPObjectDelete( { {}, "object_delete_timeout", "Timed out waiting for the server to confirm the object deletion." } );
    } );
    m_mcp_object_color_timer.setSingleShot( true );
    m_mcp_object_color_timer.setInterval( 110000 );
    connect( &m_mcp_object_color_timer, &QTimer::timeout, this, [this]() {
        m_server_polygon_colors_to_confirm.remove( m_mcp_object_color_uuid );
        finishMCPObjectColor( { {}, "object_color_timeout", "Timed out waiting for the server to confirm the object color." } );
    } );
    m_mcp_object_opacity_timer.setSingleShot( true );
    m_mcp_object_opacity_timer.setInterval( 110000 );
    connect( &m_mcp_object_opacity_timer, &QTimer::timeout, this, [this]() {
        finishMCPObjectOpacity( { {}, "object_opacity_timeout", "Timed out waiting for the server to confirm the object opacity." } );
    } );
    m_mcp_particle_limit_timer.setSingleShot( true );
    m_mcp_particle_limit_timer.setInterval( 110000 );
    connect( &m_mcp_particle_limit_timer, &QTimer::timeout, this, [this]() {
        finishMCPParticleLimit( { {}, "particle_limit_timeout", "Timed out waiting for the server to confirm the particle limit." } );
    } );
    m_mcp_object_coordinate_timer.setSingleShot( true );
    m_mcp_object_coordinate_timer.setInterval( 110000 );
    connect( &m_mcp_object_coordinate_timer, &QTimer::timeout, this, [this]() {
        finishMCPObjectCoordinate( { {}, "object_coordinate_timeout", "Timed out waiting for the server to confirm the object coordinates." } );
    } );

    // NOTE:(extraOpacityFactor)は一時的に無効にしています。必要になったら下記のコードの削除とextraOpacityFactorに関係するコードのコメント文を元に戻せば使えるはずです。
    ui->extraOpacityFactorLabel->setVisible( false );
    ui->extraOpacityFactorDoubleSpinBox->setVisible( false );

    m_model->setHorizontalHeaderLabels( { "Name", "Format", "Display", "Keep Initial", "Keep Final" } );
    ui->treeView->setModel( m_model );
    // Both local deletion and server deletion remove rows on the GUI thread.
    connect( m_model, &QAbstractItemModel::rowsRemoved, this, [this]()
    {
        if( m_model->rowCount() == 0 ) invalidateDataRequests();
    } );

    ui->exportPushButton->setCheckable( true );
    ui->colorClickableLabel->setAutoFillBackground( true );

    m_group_common_object_widgets =
        {
            ui->nameLabel             , ui->nameLineEdit       ,
            ui->formatLabel           , ui->formatLineEdit     ,
            ui->directoryLabel        , ui->directoryLineEdit  ,
            ui->timeStepLabel         , ui->timeStepMinLineEdit, ui->timeStepMaxLineEdit,
            ui->focusLabel            , ui->focusCheckBox      ,
            ui->objectCoordsGroupBox  ,
            ui->externalCoordsGroupBox,
        };

    m_group_common_server_point_object_widgets =
        {
            ui->particleLimitLabel      , ui->particleLimitSpinBox,
            // NOTE:(extraOpacityFactor)は一時的に無効にしています。必要になったら下記のコードの削除とextraOpacityFactorに関係するコードのコメント文を元に戻せば使えるはずです。
            // ui->extraOpacityFactorLabel , ui->extraOpacityFactorDoubleSpinBox,
        };

    m_group_client_server_point_object_widgets =
        {
            ui->numberOfVectorLabel   , ui->numberOfVectorLineEdit   ,
            ui->numberOfElementsLabel , ui->numberOfElementsLineEdit ,
            ui->numberOfSubvolumeLabel, ui->numberOfSubvolumeLineEdit,
            ui->numberOfNodesLabel    , ui->numberOfNodesLineEdit    ,
            ui->elementTypeLabel      , ui->elementTypeLineEdit      ,
            ui->fileTypeLabel         , ui->fileTypeLineEdit         ,
            ui->stepNumberLabel       , ui->stepNumberLineEdit       ,
            ui->coordinateLabel       , ui->coordinateXLineEdit      , ui->coordinateYLineEdit, ui->coordinateZLineEdit,
            ui->exportLabel           , ui->exportPushButton         ,
        };

    m_group_nontexture_polygon_object_widgets =
        {
            ui->colorLabel  , ui->colorClickableLabel,
            ui->opacityLabel, ui->opacityDoubleSpinBox,
        };

    // NOTE:起動直後にオブジェクトはないので非表示にする。
    setWidgetsVisible( m_group_common_object_widgets             , false );
    setWidgetsVisible( m_group_common_server_point_object_widgets, false );
    setWidgetsVisible( m_group_client_server_point_object_widgets, false );
    setWidgetsVisible( m_group_nontexture_polygon_object_widgets , false );

    connect( ui->treeView->selectionModel(), &QItemSelectionModel::selectionChanged, this, &ObjectEditor::onSelectionChanged );

    // 全オブジェクト共通
    connect( ui->focusCheckBox                  , &QCheckBox::toggled                   , this, &ObjectEditor::onFocusCheckBoxToggled );

    // サーバポイントオブジェクト(ClientServer/In-Situ共通)
    connect( ui->particleLimitSpinBox           , &QSpinBox::valueChanged               , this, &ObjectEditor::onParticleLimitSpinBoxValueChanged );
    // NOTE:(extraOpacityFactor)は一時的に無効にしています。必要になったら下記のコードの削除とextraOpacityFactorに関係するコードのコメント文を元に戻せば使えるはずです。
    // connect( ui->extraOpacityFactorDoubleSpinBox, &QDoubleSpinBox::valueChanged         , this, &ObjectEditor::onExtraOpacityFactorDoubleSpinBoxValueChanged );

    // サーバポイントオブジェクト(ClientServerのみ)
    connect( ui->coordinateXLineEdit            , &QLineEdit::textChanged               , this, &ObjectEditor::onCoordinateLineEditTextChanged );
    connect( ui->coordinateYLineEdit            , &QLineEdit::textChanged               , this, &ObjectEditor::onCoordinateLineEditTextChanged );
    connect( ui->coordinateZLineEdit            , &QLineEdit::textChanged               , this, &ObjectEditor::onCoordinateLineEditTextChanged );
    connect( ui->exportPushButton               , &QPushButton::clicked                 , this, &ObjectEditor::onExportButtonClicked );

    // テスクチャ無しポリゴン(.stlのみ) // FIXME:KVSMLPolygonObjectは不透明度のみ操作できるようにしたほうがいいかもしれません。
    connect( ui->colorClickableLabel            , &ClickableLabel::doubleClicked        , this, &ObjectEditor::onColorLabelDoubleClicked );
    connect( ui->opacityDoubleSpinBox           , &QDoubleSpinBox::valueChanged         , this, &ObjectEditor::onOpacityDoubleSpinBoxValueChanged );

    connect( ui->browsePushButton               , &QPushButton::clicked                 , this, &ObjectEditor::onBrowse );
    connect( ui->deletePushButton               , &QPushButton::clicked                 , this, &ObjectEditor::onDelete );
    connect( ui->applyPushButton                , &QPushButton::clicked                 , this, &ObjectEditor::onApply );    
}

ObjectEditor::~ObjectEditor()
{
    delete ui;
}

void ObjectEditor::reset()
{
    finishMCPObjectLoad( "server_disconnected", "The server disconnected during object registration." );
    finishMCPObjectDelete( { {}, "server_disconnected", "The server disconnected during object deletion." } );
    finishMCPObjectColor( { {}, "server_disconnected", "The server disconnected during the object color update." } );
    finishMCPObjectOpacity( { {}, "server_disconnected", "The server disconnected during the object opacity update." } );
    finishMCPParticleLimit( { {}, "server_disconnected", "The server disconnected during the particle limit update." } );
    finishMCPObjectCoordinate( { {}, "server_disconnected", "The server disconnected during the object coordinate update." } );
    if( !m_model ) { return; }

    m_glyph_refresh_request_id.clear();
    m_pending_request_time_step = -1;
    ++m_request_serial; // Reject queued callbacks from the previous connection.
    invalidateDataRequests();
    m_is_waiting_local_request = false;
    m_is_waiting_server_request = false;
    emit dataRequestDiscarded();

    if( m_screen && m_screen->scene() )
    {
        const int rows = m_model->rowCount();
        for( int row = 0; row < rows; ++row )
        {
            QStandardItem* item = m_model->item( row, 0 );
            if( !item ) continue;

            const QVariant v = item->data( Qt::UserRole );
            if( !v.canConvert<ObjectInfoExtractor::ObjectInfo>() ) continue;

            const auto info = v.value<ObjectInfoExtractor::ObjectInfo>();
            if( info.objectID.first != -1 )
            {
                m_screen->scene()->removeObject( info.objectID.first );
            }
        }
    }

    if( m_model->rowCount() > 0 )
    {
        m_model->removeRows( 0, m_model->rowCount() );
    }

    calculateTotalMinMaxTimeStep();
    if( m_screen ) m_screen->update();

    setWidgetsVisible( m_group_common_object_widgets,              false );
    setWidgetsVisible( m_group_common_server_point_object_widgets, false );
    setWidgetsVisible( m_group_client_server_point_object_widgets, false );
    setWidgetsVisible( m_group_nontexture_polygon_object_widgets,  false );
}

void ObjectEditor::setEnsembleTransferFunctionEditor( EnsembleTransferFunctionEditor* editor )
{
    m_ensemble_transfer_function_editor = editor;
}

void ObjectEditor::onOperatorStateUpdate( const bool operatorState )
{
    m_is_operator = operatorState;

    const int rows = m_model->rowCount();
    for( int r = 0; r < rows; ++r )
    {
        if( auto* displayItem     = m_model->item( r, 2 ) ) { displayItem    ->setEnabled( m_is_operator ); }
        if( auto* keepInitialItem = m_model->item( r, 3 ) ) { keepInitialItem->setEnabled( m_is_operator ); }
        if( auto* keepFinalItem   = m_model->item( r, 4 ) ) { keepFinalItem  ->setEnabled( m_is_operator ); }
    }

    ui->focusCheckBox                  ->setEnabled( m_is_operator );
    ui->particleLimitSpinBox           ->setEnabled( m_is_operator );
    ui->extraOpacityFactorDoubleSpinBox->setEnabled( m_is_operator );
    ui->coordinateXLineEdit            ->setEnabled( m_is_operator );
    ui->coordinateYLineEdit            ->setEnabled( m_is_operator );
    ui->coordinateZLineEdit            ->setEnabled( m_is_operator );
    ui->colorClickableLabel            ->setEnabled( m_is_operator );
    ui->opacityDoubleSpinBox           ->setEnabled( m_is_operator );
    ui->browsePushButton               ->setEnabled( m_is_operator );
    ui->deletePushButton               ->setEnabled( m_is_operator );
    ui->applyPushButton                ->setEnabled( m_is_operator );
}

void ObjectEditor::onUnpack( const QByteArray& binary )
{
    if( m_glyph_refresh_request_id.isEmpty() ) unpackServerData( binary );
}

// 現在の Glyph 更新の応答だけを、共通の取り込み処理に渡す。
void ObjectEditor::onGlyphRefreshData( const QString& requestId, const QByteArray& body )
{
    if( requestId.isEmpty() || requestId != m_glyph_refresh_request_id || !m_is_waiting_server_request ) return;
    if( m_request_generation != m_data_generation || body.size() < static_cast<qsizetype>( sizeof(int) ) )
        return failGlyphRefresh( requestId, "data_request_discarded", "The Glyph refresh data was discarded." );

    int timeStep = -1;
    std::memcpy( &timeStep, body.constData(), sizeof(timeStep) );
    if( timeStep != m_pending_request_time_step )
        return failGlyphRefresh( requestId, "time_step_mismatch", "The Glyph refresh response did not match the requested time step." );

    unpackServerData( body );
    if( requestId == m_glyph_refresh_request_id && m_is_waiting_server_request )
        failGlyphRefresh( requestId, "data_request_discarded", "The Glyph refresh data was discarded." );
}

// Server または応答形式のエラーを、対応する更新要求に通知する。
void ObjectEditor::onGlyphRefreshFailed( const QString& requestId, const QString& message )
{
    failGlyphRefresh( requestId, "data_request_discarded",
                      message.isEmpty() ? QStringLiteral( "The server rejected the Glyph refresh." ) : message );
}

// 一致する更新を取り消し、遅れて完了したローカル読み込みも無効にする。
void ObjectEditor::cancelGlyphRefresh( const QString& requestId )
{
    if( requestId.isEmpty() || requestId != m_glyph_refresh_request_id ) return;
    m_glyph_refresh_request_id.clear();
    ++m_request_serial;
    m_pending_request_time_step = -1;
    m_is_waiting_local_request = false;
    m_is_waiting_server_request = false;
    emit dataRequestDiscarded();
}

// 対応する更新だけを取り消し、呼び出し元へエラーを返す。
void ObjectEditor::failGlyphRefresh( const QString& requestId, const QString& code, const QString& message )
{
    if( requestId.isEmpty() || requestId != m_glyph_refresh_request_id ) return;
    const auto id = requestId;
    cancelGlyphRefresh( id );
    emit glyphRefreshFinished( id, -1, code, message );
}

// 照合済みのサーバデータを展開してシーンに適用する。
void ObjectEditor::unpackServerData( const QByteArray& binary )
{
    qDebug() << "[Client][ObjectEditor] onUnpack bytes =" << binary.size();
    if( binary.size() < static_cast<int>( sizeof(int) ) )
    {
        qDebug() << "[Client][ObjectEditor] binary too small for timestep.";
        return;
    }

    const char* dataPtr = binary.constData();
    std::size_t offset = 0;

    // Time Step
    int timeStep = 0;
    std::memcpy( &timeStep, dataPtr + offset, sizeof(int) );
    offset += sizeof(int);
    qDebug() << "[Client][ObjectEditor] unpack timestep =" << timeStep
             << "model rows =" << m_model->rowCount();

    if( m_pending_request_time_step >= 0 )
    {
        if( !m_is_waiting_server_request || timeStep != m_pending_request_time_step ) return;
        if( m_request_generation != m_data_generation )
        {
            // Drain the old server reply before accepting another request,
            // including one for the same step. Do not unpack it into new rows.
            completeServerDataRequest( timeStep );
            return;
        }
    }
    if( m_model->rowCount() == 0 ) return;

    // 送信されてきたUUIDを記録する
    std::unordered_set<std::string> receivedUUIDs;
    int receivedObjects = 0;
    int matchedObjects = 0;

    while( offset < static_cast<size_t>( binary.size() ) )
    {
        // NOTE:UUIDの読み取り
        uint32_t uuidLen = 0;

        std::memcpy( &uuidLen, dataPtr + offset, sizeof(uint32_t) );
        offset += sizeof(uint32_t);

        if( offset + uuidLen > static_cast<size_t>( binary.size() ) ) break; // uuidLenが正常値か検証

        std::string uuid( uuidLen, '\0' );
        std::memcpy( uuid.data(), dataPtr + offset, uuidLen );
        offset += uuidLen;
        ++receivedObjects;
        qDebug() << "[Client][ObjectEditor] object payload uuid =" << QString::fromStdString( uuid )
                 << "uuidLen =" << uuidLen
                 << "offset =" << static_cast<qulonglong>( offset );

        receivedUUIDs.insert( uuid );

        // A broadcast for a deleted dataset must not complete a newly registered
        // dataset. Unknown UUID payloads cannot be decoded using its format.
        bool knownUUID = false;
        for( int row = 0; row < m_model->rowCount(); ++row )
        {
            const auto* item = m_model->item( row, 0 );
            if( !item ) continue;
            const auto value = item->data( Qt::UserRole );
            if( value.canConvert<ObjectInfoExtractor::ObjectInfo>() &&
                value.value<ObjectInfoExtractor::ObjectInfo>().uuid == uuid )
            {
                knownUUID = true;
                break;
            }
        }
        if( !knownUUID ) return;

        int currentImportedTimeStep;
        std::memcpy( &currentImportedTimeStep, dataPtr + offset, sizeof(int) );
        offset += sizeof(int);

        // NOTE:モデル内のUUIDと一致する場合objectを更新する。
        bool matched = false;
        for( int row = 0; row < m_model->rowCount(); ++row )
        {
            QStandardItem* nameItem = m_model->item( row, 0 );
            QVariant var = nameItem->data( Qt::UserRole );
            if( !var.canConvert<ObjectInfoExtractor::ObjectInfo>() ) continue;

            ObjectInfoExtractor::ObjectInfo info = var.value<ObjectInfoExtractor::ObjectInfo>();

            if( info.uuid != uuid ) continue;
            matched = true;
            ++matchedObjects;

            // NOTE:UUIDが一致したのでobjectを更新

            info.currentImportedTimeStep = currentImportedTimeStep;

            switch( info.format )
            {
            case ObjectInfoExtractor::ClientServerPointObject:
            case ObjectInfoExtractor::InsituServerPointObject:
            case ObjectInfoExtractor::PointObjectKVSML:
            {
                std::size_t numberOfVertices = 0;
                std::memcpy( &numberOfVertices, dataPtr + offset, sizeof(size_t) );
                offset += sizeof(size_t);
                qDebug() << "[Client][ObjectEditor] point object matched row =" << row
                         << "vertices =" << static_cast<qulonglong>( numberOfVertices )
                         << "currentImportedTimeStep =" << currentImportedTimeStep;

                kvs::ValueArray<kvs::Real32> coords( numberOfVertices * 3 );
                std::memcpy( coords.data(), dataPtr + offset, sizeof(kvs::Real32) * 3 * numberOfVertices );
                offset += sizeof(kvs::Real32) * 3 * numberOfVertices;

                kvs::ValueArray<kvs::UInt8> colors( numberOfVertices * 3 );
                std::memcpy( colors.data(), dataPtr + offset, sizeof(kvs::UInt8) * 3 * numberOfVertices );
                offset += sizeof(kvs::UInt8) * 3 * numberOfVertices;

                kvs::ValueArray<kvs::Real32> normals( numberOfVertices * 3 );
                std::memcpy( normals.data(), dataPtr + offset, sizeof(kvs::Real32) * 3 * numberOfVertices );
                offset += sizeof(kvs::Real32) * 3 * numberOfVertices;

                kvs::Vec3 minObjectCoords;
                std::memcpy( minObjectCoords.data(), dataPtr + offset, sizeof(kvs::Real32) * 3 );
                offset += sizeof(kvs::Real32) * 3;

                kvs::Vec3 maxObjectCoords;
                std::memcpy ( maxObjectCoords.data(), dataPtr + offset, sizeof(kvs::Real32) * 3 );
                offset += sizeof(kvs::Real32) * 3;

                auto* object = new kvs::PointObject();
                object->setCoords( coords );
                object->setColors( colors );
                object->setNormals( normals );
                object->setMinMaxObjectCoords( minObjectCoords, maxObjectCoords );
                object->setMinMaxExternalCoords( minObjectCoords, maxObjectCoords );

                info.object = object;
                break;
            }
            case ObjectInfoExtractor::PointObjectLAS:
            case ObjectInfoExtractor::PointObjectPTS:
            {
                std::size_t numberOfVertices = 0;
                std::memcpy( &numberOfVertices, dataPtr + offset, sizeof(size_t) );
                offset += sizeof(size_t);
                qDebug() << "[Client][ObjectEditor] point object LAS/PTS matched row =" << row
                         << "vertices =" << static_cast<qulonglong>( numberOfVertices )
                         << "currentImportedTimeStep =" << currentImportedTimeStep;

                kvs::ValueArray<kvs::Real32> coords( numberOfVertices * 3 );
                std::memcpy( coords.data(), dataPtr + offset, sizeof(kvs::Real32) * 3 * numberOfVertices );
                offset += sizeof(kvs::Real32) * 3 * numberOfVertices;

                kvs::ValueArray<kvs::UInt8> colors( numberOfVertices * 3 );
                std::memcpy( colors.data(), dataPtr + offset, sizeof(kvs::UInt8) * 3 * numberOfVertices );
                offset += sizeof(kvs::UInt8) * 3 * numberOfVertices;

                kvs::Vec3 minObjectCoords;
                std::memcpy( minObjectCoords.data(), dataPtr + offset, sizeof(kvs::Real32) * 3 );
                offset += sizeof(kvs::Real32) * 3;

                kvs::Vec3 maxObjectCoords;
                std::memcpy ( maxObjectCoords.data(), dataPtr + offset, sizeof(kvs::Real32) * 3 );
                offset += sizeof(kvs::Real32) * 3;

                auto* object = new kvs::PointObject();
                object->setCoords( coords );
                object->setColors( colors );;
                object->setMinMaxObjectCoords( minObjectCoords, maxObjectCoords );
                object->setMinMaxExternalCoords( minObjectCoords, maxObjectCoords );

                info.object = object;
                break;
            }
            case ObjectInfoExtractor::ServerGlyphObject:
            case ObjectInfoExtractor::PolygonObjectKVSML:
            case ObjectInfoExtractor::PolygonObjectSTL:
            {
                kvs::PolygonObject::PolygonType polygonType;
                std::memcpy( &polygonType, dataPtr + offset, sizeof(kvs::PolygonObject::PolygonType) );
                offset += sizeof(kvs::PolygonObject::PolygonType);

                kvs::PolygonObject::ColorType colorType;
                std::memcpy( &colorType, dataPtr + offset, sizeof(kvs::PolygonObject::ColorType) );
                offset += sizeof(kvs::PolygonObject::ColorType);

                kvs::PolygonObject::NormalType normalType;
                std::memcpy( &normalType, dataPtr + offset, sizeof(kvs::PolygonObject::NormalType) );
                offset += sizeof(kvs::PolygonObject::NormalType);

                std::size_t nCoords;
                std::memcpy( &nCoords, dataPtr + offset, sizeof(size_t) );
                offset += sizeof(size_t);
                qDebug() << "[Client][ObjectEditor] polygon/glyph matched row =" << row
                         << "coords count =" << static_cast<qulonglong>( nCoords )
                         << "currentImportedTimeStep =" << currentImportedTimeStep;

                kvs::ValueArray<kvs::Real32> coords( nCoords );
                std::memcpy( coords.data(), dataPtr + offset, sizeof(kvs::Real32) * nCoords );
                offset += sizeof(kvs::Real32) * nCoords;

                std::size_t nColors;
                std::memcpy( &nColors, dataPtr + offset, sizeof(size_t) );
                offset += sizeof(size_t);

                kvs::ValueArray<kvs::UInt8> colors( nColors );
                std::memcpy( colors.data(), dataPtr + offset, sizeof(kvs::UInt8) * nColors );
                offset += sizeof(kvs::UInt8) * nColors;

                std::size_t nNormals;
                std::memcpy( &nNormals, dataPtr + offset, sizeof(size_t) );
                offset += sizeof(size_t);

                kvs::ValueArray<kvs::Real32> normals( nNormals );
                std::memcpy( normals.data(), dataPtr + offset, sizeof(kvs::Real32) * nNormals );
                offset += sizeof(kvs::Real32) * nNormals;

                std::size_t nConnections;
                std::memcpy( &nConnections, dataPtr + offset, sizeof(size_t) );
                offset += sizeof(size_t);

                kvs::ValueArray<kvs::UInt32> connections( nConnections );
                std::memcpy( connections.data(), dataPtr + offset, sizeof(kvs::UInt32) * nConnections );
                offset += sizeof(kvs::UInt32) * nConnections;

                std::size_t nOpacities;
                std::memcpy( &nOpacities, dataPtr + offset, sizeof(size_t) );
                offset += sizeof(size_t);

                kvs::ValueArray<kvs::UInt8> opacities( nOpacities );
                std::memcpy( opacities.data(), dataPtr + offset, sizeof(kvs::UInt8) * nOpacities );
                offset += sizeof(kvs::UInt8) * nOpacities;

                kvs::Vec3 minObjectCoords;
                std::memcpy( minObjectCoords.data(), dataPtr + offset, sizeof(kvs::Real32) * 3 );
                offset += sizeof(kvs::Real32) * 3;

                kvs::Vec3 maxObjectCoords;
                std::memcpy ( maxObjectCoords.data(), dataPtr + offset, sizeof(kvs::Real32) * 3 );
                offset += sizeof(kvs::Real32) * 3;

                auto* object = new kvs::PolygonObject();
                object->setPolygonType( polygonType );
                object->setColorType( colorType );
                object->setNormalType( normalType );
                object->setCoords( coords );
                object->setColors( colors );
                object->setNormals( normals );
                object->setConnections( connections );
                object->setOpacities( opacities );
                object->setMinMaxObjectCoords( minObjectCoords, maxObjectCoords );
                object->setMinMaxExternalCoords( minObjectCoords, maxObjectCoords );

                info.object = object;
                break;
            }
#ifdef ASSIMP
            case ObjectInfoExtractor::PolygonObject3DS:
            case ObjectInfoExtractor::PolygonObjectFBX:
            {
                kvs::TexturedPolygonObject::PolygonType polygonType;
                std::memcpy( &polygonType, dataPtr + offset, sizeof(kvs::TexturedPolygonObject::PolygonType) );
                offset += sizeof(kvs::TexturedPolygonObject::PolygonType);

                kvs::TexturedPolygonObject::ColorType colorType;
                std::memcpy( &colorType, dataPtr + offset, sizeof(kvs::TexturedPolygonObject::ColorType) );
                offset += sizeof(kvs::TexturedPolygonObject::ColorType);

                kvs::TexturedPolygonObject::NormalType normalType;
                std::memcpy( &normalType, dataPtr + offset, sizeof(kvs::TexturedPolygonObject::NormalType) );
                offset += sizeof(kvs::TexturedPolygonObject::NormalType);

                std::size_t nCoords;
                std::memcpy( &nCoords, dataPtr + offset, sizeof(size_t) );
                offset += sizeof(size_t);

                kvs::ValueArray<kvs::Real32> coords( nCoords );
                std::memcpy( coords.data(), dataPtr + offset, sizeof(kvs::Real32) * nCoords );
                offset += sizeof(kvs::Real32) * nCoords;

                std::size_t nColors;
                std::memcpy( &nColors, dataPtr + offset, sizeof(size_t) );
                offset += sizeof(size_t);

                kvs::ValueArray<kvs::UInt8> colors( nColors );
                std::memcpy( colors.data(), dataPtr + offset, sizeof(kvs::UInt8) * nColors );
                offset += sizeof(kvs::UInt8) * nColors;

                std::size_t nNormals;
                std::memcpy( &nNormals, dataPtr + offset, sizeof(size_t) );
                offset += sizeof(size_t);

                kvs::ValueArray<kvs::Real32> normals( nNormals );
                std::memcpy( normals.data(), dataPtr + offset, sizeof(kvs::Real32) * nNormals );
                offset += sizeof(kvs::Real32) * nNormals;

                std::size_t nConnections;
                std::memcpy( &nConnections, dataPtr + offset, sizeof(size_t) );
                offset += sizeof(size_t);

                kvs::ValueArray<kvs::UInt32> connections( nConnections );
                std::memcpy( connections.data(), dataPtr + offset, sizeof(kvs::UInt32) * nConnections );
                offset += sizeof(kvs::UInt32) * nConnections;

                std::size_t nOpacities;
                std::memcpy( &nOpacities, dataPtr + offset, sizeof(size_t) );
                offset += sizeof(size_t);

                kvs::ValueArray<kvs::UInt8> opacities( nOpacities );
                std::memcpy( opacities.data(), dataPtr + offset, sizeof(kvs::UInt8) * nOpacities );
                offset += sizeof(kvs::UInt8) * nOpacities;

                std::size_t nTexture2DCoords;
                std::memcpy( &nTexture2DCoords, dataPtr + offset, sizeof(size_t) );
                offset += sizeof(size_t);

                kvs::ValueArray<kvs::Real32> texture2DCoords( nTexture2DCoords );
                std::memcpy( texture2DCoords.data(), dataPtr + offset, sizeof(kvs::Real32) * nTexture2DCoords );
                offset += sizeof(kvs::Real32) * nTexture2DCoords;

                std::size_t nTextureIds;
                std::memcpy( &nTextureIds, dataPtr + offset, sizeof(size_t) );
                offset += sizeof(size_t);

                kvs::ValueArray<kvs::UInt32> textureIds( nTextureIds );
                std::memcpy( textureIds.data(), dataPtr + offset, sizeof(kvs::UInt32) * nTextureIds );
                offset += sizeof(kvs::UInt32) * nTextureIds;

                // --- mapIdToColorArray ---
                std::size_t mapColorSize;
                memcpy( &mapColorSize, dataPtr + offset, sizeof(size_t) );
                offset += sizeof(size_t);

                std::map<kvs::UInt32, kvs::ValueArray<kvs::UInt8>> mapColor;

                for( std::size_t i = 0; i < mapColorSize; i++ )
                {
                    kvs::UInt32 id;
                    memcpy( &id, dataPtr + offset, sizeof(kvs::UInt32) );
                    offset += sizeof(kvs::UInt32);

                    std::size_t arrSize;
                    memcpy( &arrSize, dataPtr + offset, sizeof(size_t) );
                    offset += sizeof(size_t);

                    kvs::ValueArray<kvs::UInt8> arr(arrSize);
                    memcpy( arr.data(), dataPtr + offset, arrSize );
                    offset += arrSize;

                    mapColor[id] = arr;
                }

                // --- width ---
                std::size_t mapWSize;
                memcpy( &mapWSize, dataPtr + offset, sizeof(size_t) );
                offset += sizeof(size_t);

                std::map<kvs::UInt32, kvs::UInt32> mapW;

                for( std::size_t i = 0; i < mapWSize; i++ )
                {
                    kvs::UInt32 id, w;
                    memcpy( &id, dataPtr + offset, sizeof(kvs::UInt32) );
                    offset += sizeof(kvs::UInt32);
                    memcpy( &w, dataPtr + offset, sizeof(kvs::UInt32) );
                    offset += sizeof(kvs::UInt32);
                    mapW[id] = w;
                }

                // --- height ---
                std::size_t mapHSize;
                memcpy( &mapHSize, dataPtr + offset, sizeof(size_t) );
                offset += sizeof(size_t);

                std::map<kvs::UInt32, kvs::UInt32> mapH;

                for( std::size_t i = 0; i < mapHSize; i++ )
                {
                    kvs::UInt32 id, h;
                    memcpy( &id, dataPtr + offset, sizeof(kvs::UInt32) );
                    offset += sizeof(kvs::UInt32);
                    memcpy( &h, dataPtr + offset, sizeof(kvs::UInt32) );
                    offset += sizeof(kvs::UInt32);
                    mapH[id] = h;
                }

                kvs::Vec3 minObjectCoords;
                std::memcpy( minObjectCoords.data(), dataPtr + offset, sizeof(kvs::Real32) * 3 );
                offset += sizeof(kvs::Real32) * 3;

                kvs::Vec3 maxObjectCoords;
                std::memcpy ( maxObjectCoords.data(), dataPtr + offset, sizeof(kvs::Real32) * 3 );
                offset += sizeof(kvs::Real32) * 3;

                auto* object = new kvs::TexturedPolygonObject();
                object->setPolygonType( polygonType );
                object->setColorType( colorType );
                object->setNormalType( normalType );
                object->setCoords( coords );
                object->setColors( colors );
                object->setNormals( normals );
                object->setConnections( connections );
                object->setOpacities( opacities );
                object->setTexture2DCoords( texture2DCoords );
                object->setTextureIds( textureIds );
                object->setMapIdToColorArray( mapColor );
                object->setMapIdToImageWidth( mapW );
                object->setMapIdToImageHeight( mapH );
                object->setMinMaxObjectCoords( minObjectCoords, maxObjectCoords );
                object->setMinMaxExternalCoords( minObjectCoords, maxObjectCoords );

                info.object = object;
                break;
            }
#endif
            case ObjectInfoExtractor::LineObjectKVSML:
            {
                kvs::LineObject::LineType lineType;
                std::memcpy( &lineType, dataPtr + offset, sizeof(kvs::LineObject::LineType) );
                offset += sizeof(kvs::LineObject::LineType);

                kvs::LineObject::ColorType colorType;
                std::memcpy( &colorType, dataPtr + offset, sizeof(kvs::LineObject::ColorType) );
                offset += sizeof(kvs::LineObject::ColorType);

                // kvs::LineObject::NormalType normalType;
                // std::memcpy( &normalType, dataPtr + offset, sizeof(kvs::LineObject::NormalType) );
                // offset += sizeof(kvs::LineObject::NormalType);

                std::size_t nCoords;
                std::memcpy( &nCoords, dataPtr + offset, sizeof(size_t) );
                offset += sizeof(size_t);

                kvs::ValueArray<kvs::Real32> coords( nCoords );
                std::memcpy( coords.data(), dataPtr + offset, sizeof(kvs::Real32) * nCoords );
                offset += sizeof(kvs::Real32) * nCoords;

                std::size_t nColors;
                std::memcpy( &nColors, dataPtr + offset, sizeof(size_t) );
                offset += sizeof(size_t);

                kvs::ValueArray<kvs::UInt8> colors( nColors );
                std::memcpy( colors.data(), dataPtr + offset, sizeof(kvs::UInt8) * nColors );
                offset += sizeof(kvs::UInt8) * nColors;

                std::size_t nNormals;
                std::memcpy( &nNormals, dataPtr + offset, sizeof(size_t) );
                offset += sizeof(size_t);

                kvs::ValueArray<kvs::Real32> normals( nNormals );
                std::memcpy( normals.data(), dataPtr + offset, sizeof(kvs::Real32) * nNormals );
                offset += sizeof(kvs::Real32) * nNormals;

                std::size_t nConnections;
                std::memcpy( &nConnections, dataPtr + offset, sizeof(size_t) );
                offset += sizeof(size_t);

                kvs::ValueArray<kvs::UInt32> connections( nConnections );
                std::memcpy( connections.data(), dataPtr + offset, sizeof(kvs::UInt32) * nConnections );
                offset += sizeof(kvs::UInt32) * nConnections;

                std::size_t nSizes;
                std::memcpy( &nSizes, dataPtr + offset, sizeof(size_t) );
                offset += sizeof(size_t);

                kvs::ValueArray<kvs::Real32> sizes( nSizes );
                std::memcpy( sizes.data(), dataPtr + offset, sizeof(kvs::Real32) * nSizes );
                offset += sizeof(kvs::Real32) * nSizes;

                kvs::Vec3 minObjectCoords;
                std::memcpy( minObjectCoords.data(), dataPtr + offset, sizeof(kvs::Real32) * 3 );
                offset += sizeof(kvs::Real32) * 3;

                kvs::Vec3 maxObjectCoords;
                std::memcpy ( maxObjectCoords.data(), dataPtr + offset, sizeof(kvs::Real32) * 3 );
                offset += sizeof(kvs::Real32) * 3;

                auto* object = new kvs::LineObject();
                object->setLineType( lineType );
                object->setColorType( colorType );
                // object->setNormalType( normalType2 );
                object->setCoords( coords );
                object->setColors( colors );
                object->setNormals( normals );
                object->setConnections( connections );
                object->setSizes( sizes );
                object->setMinMaxObjectCoords( minObjectCoords, maxObjectCoords );
                object->setMinMaxExternalCoords( minObjectCoords, maxObjectCoords );

                info.object = object;
                break;
            }
            default:
                break;
            }
            nameItem->setData( QVariant::fromValue( info ), Qt::UserRole );
            break;
        }
        if( !matched )
        {
            qDebug() << "[Client][ObjectEditor] WARNING: received uuid is not in model. uuid ="
                     << QString::fromStdString( uuid )
                     << "offset =" << static_cast<qulonglong>( offset );
        }
    }

    qDebug() << "[Client][ObjectEditor] unpack loop done receivedObjects =" << receivedObjects
             << "matchedObjects =" << matchedObjects
             << "final offset =" << static_cast<qulonglong>( offset )
             << "binary size =" << binary.size();

    // NOTE:受信していないUUIDのobjectをnullptrに更新する
    for( int row = 0; row < m_model->rowCount(); ++row )
    {
        QStandardItem* nameItem = m_model->item( row, 0 );
        QVariant var = nameItem->data( Qt::UserRole );
        if( !var.canConvert<ObjectInfoExtractor::ObjectInfo>() ) continue;

        ObjectInfoExtractor::ObjectInfo info = var.value<ObjectInfoExtractor::ObjectInfo>();

        if( IsServerManagedObject( *m_viz_mode, info.format ) && receivedUUIDs.find( info.uuid ) == receivedUUIDs.end() )
        {
            info.object = nullptr;
            nameItem->setData( QVariant::fromValue( info ), Qt::UserRole );
        }
    }

    if( m_pending_request_time_step >= 0 ) completeServerDataRequest( timeStep );
    else if( !receivedUUIDs.empty() ) dataRequestComplete( timeStep, true, false, true );
}

void ObjectEditor::onReceiveObjectInfoParameter( const QJsonObject& payload )
{
    if( payload.contains( QString::fromUtf8( Protocol::Key::RequestId ) ) )
    {
        onMCPObjectColorResponse( payload );
        onMCPObjectOpacityResponse( payload );
        onMCPParticleLimitResponse( payload );
        onMCPObjectCoordinateResponse( payload );
        return;
    }

    if( payload.contains( QString::fromUtf8( Protocol::Key::ResultMinObjectCoords ) ) )
    {
        QJsonArray a = payload[QString::fromUtf8( Protocol::Key::ResultMinObjectCoords )].toArray();
        if( a.size() == 3 )
        {
            m_result_min_object_coords = kvs::Vec3( a[0].toDouble(), a[1].toDouble(), a[2].toDouble() );
        }
    }

    if( payload.contains( QString::fromUtf8( Protocol::Key::ResultMaxObjectCoords ) ) )
    {
        QJsonArray a = payload[QString::fromUtf8( Protocol::Key::ResultMaxObjectCoords )].toArray();
        if( a.size() == 3 )
        {
            m_result_max_object_coords = kvs::Vec3( a[0].toDouble(), a[1].toDouble(), a[2].toDouble() );
        }
    }

    if( payload.contains( QString::fromUtf8( Protocol::Key::Objects ) ) && payload[QString::fromUtf8( Protocol::Key::Objects )].isArray() )
    {
        const QJsonArray objects = payload[QString::fromUtf8( Protocol::Key::Objects )].toArray();

        for( const QJsonValue& value : objects )
        {
            if( !value.isObject() ) continue;

            const QJsonObject patch = value.toObject();

            if( !patch.contains( QString::fromUtf8( Protocol::Key::UUID ) ) ) continue;

            const QString uuid = patch[QString::fromUtf8( Protocol::Key::UUID )].toString();

            for( int row = 0; row < m_model->rowCount(); ++row )
            {
                QStandardItem* nameItem         = m_model->item( row, 0 );
                QStandardItem* displayItem      = m_model->item( row, 2 );
                QStandardItem* keepInitialItem  = m_model->item( row, 3 );
                QStandardItem* keepFinalItem    = m_model->item( row, 4 );
                if( !nameItem ) continue;

                QVariant var = nameItem->data( Qt::UserRole );
                if( !var.canConvert<ObjectInfoExtractor::ObjectInfo>() ) continue;

                ObjectInfoExtractor::ObjectInfo info = var.value<ObjectInfoExtractor::ObjectInfo>();

                if( QString::fromUtf8( info.uuid ) != uuid ) continue;

                // 全オブジェクト共通
                if( patch.contains( QString::fromUtf8( Protocol::Key::IsDisplay ) ) )
                {
                    SetObjectDisplay( info, *displayItem, patch[QString::fromUtf8( Protocol::Key::IsDisplay )].toBool() );
                }
                if( patch.contains( QString::fromUtf8( Protocol::Key::IsKeepInitial ) ) )
                {
                    SetObjectKeepInitial( info, *keepInitialItem, patch[QString::fromUtf8( Protocol::Key::IsKeepInitial )].toBool() );
                    if( m_scene_time_step >= 0 && m_scene_time_step < info.timeStep.first )
                        refreshLoadedObjectVisibility( info );
                }
                if( patch.contains( QString::fromUtf8( Protocol::Key::IsKeepFinal ) ) )
                {
                    SetObjectKeepFinal( info, *keepFinalItem, patch[QString::fromUtf8( Protocol::Key::IsKeepFinal )].toBool() );
                    if( m_scene_time_step >= 0 && m_scene_time_step > info.timeStep.second )
                        refreshLoadedObjectVisibility( info );
                }
                if( patch.contains( QString::fromUtf8( Protocol::Key::IsFocus ) ) )
                {
                    info.tmpIsFocus = patch[QString::fromUtf8( Protocol::Key::IsFocus )].toBool();
                    info.isFocus    = patch[QString::fromUtf8( Protocol::Key::IsFocus )].toBool();
                }

                // サーバポイントオブジェクト(ClientServer/In-Situ共通)
                if( patch.contains( QString::fromUtf8( Protocol::Key::ParticleLimit ) ) )
                {
                    info.tmpParticleLimit = patch[QString::fromUtf8( Protocol::Key::ParticleLimit )].toInt();
                    info.particleLimit    = patch[QString::fromUtf8( Protocol::Key::ParticleLimit )].toInt();
                }
                // NOTE:(extraOpacityFactor)は一時的に無効にしています。必要になったら下記のコードの削除とextraOpacityFactorに関係するコードのコメント文を元に戻せば使えるはずです。
                // if( patch.contains( QString::fromUtf8( Protocol::Key::ExtraOpacityFactor ) ) )
                // {
                //     info.tmpExtraOpacityFactor = static_cast<float>( patch[QString::fromUtf8( Protocol::Key::ExtraOpacityFactor )].toDouble() );
                //     info.extraOpacityFactor    = static_cast<float>( patch[QString::fromUtf8( Protocol::Key::ExtraOpacityFactor )].toDouble() );
                // }

                // サーバポイントオブジェクト(ClientServerのみ)
                if( patch.contains( QString::fromUtf8( Protocol::Key::CoordinateX ) ) )
                {
                    info.tmpCoordinateX = patch[QString::fromUtf8( Protocol::Key::CoordinateX )].toString().toUtf8().constData();
                    info.coordinateX    = patch[QString::fromUtf8( Protocol::Key::CoordinateX )].toString().toUtf8().constData();
                }
                if( patch.contains( QString::fromUtf8( Protocol::Key::CoordinateY ) ) )
                {
                    info.tmpCoordinateY = patch[QString::fromUtf8( Protocol::Key::CoordinateY )].toString().toUtf8().constData();
                    info.coordinateY    = patch[QString::fromUtf8( Protocol::Key::CoordinateY )].toString().toUtf8().constData();
                }
                if( patch.contains( QString::fromUtf8( Protocol::Key::CoordinateZ ) ) )
                {
                    info.tmpCoordinateZ = patch[QString::fromUtf8( Protocol::Key::CoordinateZ )].toString().toUtf8().constData();
                    info.coordinateZ    = patch[QString::fromUtf8( Protocol::Key::CoordinateZ )].toString().toUtf8().constData();
                }

                // テスクチャ無しポリゴン(.stlのみ) // FIXME:KVSMLPolygonObjectは不透明度のみ操作できるようにしたほうがいいかもしれません。
                if( patch.contains( QString::fromUtf8( Protocol::Key::PolygonColor ) ) )
                {
                    QJsonArray c = patch[QString::fromUtf8( Protocol::Key::PolygonColor )].toArray();
                    if( c.size() == 3 )
                    {
                        m_server_polygon_colors_to_confirm.remove( uuid );
                        info.polygonColor            = kvs::RGBColor( c[0].toInt(), c[1].toInt(), c[2].toInt() );
                        info.tmpPolygonColor            = kvs::RGBColor( c[0].toInt(), c[1].toInt(), c[2].toInt() );
                        info.needSameTimeStepReplace = true;
                    }
                }
                if( patch.contains( QString::fromUtf8( Protocol::Key::PolygonOpacity ) ) )
                {
                    m_server_polygon_opacities_to_confirm.remove( uuid );
                    info.polygonOpacity          = static_cast<float>( patch[QString::fromUtf8( Protocol::Key::PolygonOpacity )].toDouble() );
                    info.tmpPolygonOpacity       = static_cast<float>( patch[QString::fromUtf8( Protocol::Key::PolygonOpacity )].toDouble() );
                    info.needSameTimeStepReplace = true;
                }
                nameItem->setData( QVariant::fromValue( info ), Qt::UserRole );
                break;
            }
        }
    }

    refreshFocusCoords();

    QModelIndex currentIndex = ui->treeView->currentIndex();
    if( currentIndex.isValid() )
    {
        updateUI( currentIndex );
    }
}

// 現在のフォーカス範囲をシーン内のオブジェクトと表示座標に反映する。
void ObjectEditor::refreshFocusCoords()
{
    for( int row = 0; row < m_model->rowCount(); row++ )
    {
        QStandardItem* nameItem = m_model->item( row, 0 );
        if( !nameItem ) continue;

        QVariant var = nameItem->data( Qt::UserRole );
        if( !var.canConvert<ObjectInfoExtractor::ObjectInfo>() ) continue;

        auto info = var.value<ObjectInfoExtractor::ObjectInfo>();
        if( info.objectID.first != -1 && info.objectID.second != -1 )
        {
            m_screen->scene()->object( info.objectID.first )->setMinMaxObjectCoords( m_result_min_object_coords, m_result_max_object_coords );
            m_screen->scene()->object( info.objectID.first )->setMinMaxExternalCoords( m_result_min_object_coords, m_result_max_object_coords );
        }
    }

    m_screen->scene()->objectManager()->push_centering_xform();
    emit updateFocus( m_result_min_object_coords, m_result_max_object_coords );
    m_screen->scene()->objectManager()->updateMinMaxCoords();
    m_screen->scene()->objectManager()->updateExternalCoords();
    m_screen->scene()->objectManager()->pop_centering_xform();
    emit updateTranslation();
    m_screen->update();
}

void ObjectEditor::onReceiveSelectedFile( const QJsonObject& payload )
{
    const auto responseId = payload.value( QString::fromUtf8( Protocol::Key::RequestId ) ).toString();
    const bool fromMcp = !responseId.isEmpty();
    const bool completesMcpLoad = fromMcp && responseId == m_mcp_object_load_uuid;
    const auto status = payload.value( QString::fromUtf8( Protocol::Key::Status ) );
    if( fromMcp && status.isBool() && !status.toBool() )
    {
        if( completesMcpLoad )
            finishMCPObjectLoad( "remote_object_load_failed", payload.value( QString::fromUtf8( Protocol::Key::Message ) ).toString() );
        return;
    }

    const auto uuid = payload.value( QString::fromUtf8( Protocol::Key::UUID ) ).toString().toStdString();
    if( fromMcp && uuid.empty() )
    {
        if( completesMcpLoad )
            finishMCPObjectLoad( "object_not_registered", "The server did not return an object UUID." );
        return;
    }
    const auto isRegistered = [this, &uuid]() {
        for( int row = 0; row < m_model->rowCount(); ++row )
        {
            const auto* item = m_model->item( row, 0 );
            if( item && item->data( Qt::UserRole ).value<ObjectInfoExtractor::ObjectInfo>().uuid == uuid )
                return true;
        }
        return false;
    };
    const auto applyMcpLoad = [this, &isRegistered]() {
        if( !isRegistered() )
            finishMCPObjectLoad( "object_not_registered", "ObjectEditor could not confirm the server object registration." );
        else if( !m_web_sockets->isConnected() )
            finishMCPObjectLoad( "server_disconnected", "The server disconnected before the object changes could be applied." );
        else if( !ui->applyPushButton->isEnabled() )
            finishMCPObjectLoad( "permission_denied", "ObjectEditor controls are disabled for this client." );
        else if( !applyObjectChanges( true ) )
            finishMCPObjectLoad( "object_apply_failed", "ObjectEditor could not queue the pending changes for the server." );
        else
            finishMCPObjectLoad();
    };
    if( fromMcp && isRegistered() )
    {
        if( completesMcpLoad ) applyMcpLoad();
        return;
    }

    ObjectInfoExtractor::ObjectInfo objectInfo;

    // 全オブジェクト共通
    objectInfo.uuid                  = uuid;
    objectInfo.tmpIsDisplay          = payload[QString::fromUtf8( Protocol::Key::TmpIsDisplay )].toBool();
    objectInfo.isDisplay             = payload[QString::fromUtf8( Protocol::Key::IsDisplay )].toBool();
    objectInfo.tmpIsKeepInitial      = payload[QString::fromUtf8( Protocol::Key::TmpIsKeepInitial )].toBool();
    objectInfo.isKeepInitial         = payload[QString::fromUtf8( Protocol::Key::IsKeepInitial )].toBool();
    objectInfo.tmpIsKeepFinal        = payload[QString::fromUtf8( Protocol::Key::TmpIsKeepFinal )].toBool();
    objectInfo.isKeepFinal           = payload[QString::fromUtf8( Protocol::Key::IsKeepFinal )].toBool();
    objectInfo.name                  = payload[QString::fromUtf8( Protocol::Key::Name )].toString().toUtf8();
    objectInfo.extension             = payload[QString::fromUtf8( Protocol::Key::Extension )].toString().toUtf8();
    objectInfo.directory             = payload[QString::fromUtf8( Protocol::Key::Directory )].toString().toUtf8();
    objectInfo.format                = static_cast<ObjectInfoExtractor::Format>( payload[QString::fromUtf8( Protocol::Key::Format )].toInt() );
    QJsonArray timeStepArray         = payload[QString::fromUtf8( Protocol::Key::TimeStep )].toArray();
    objectInfo.timeStep              = { timeStepArray[0].toInt(), timeStepArray[1].toInt() };
    objectInfo.tmpIsFocus            = payload[QString::fromUtf8( Protocol::Key::TmpIsFocus )].toBool();
    objectInfo.isFocus               = payload[QString::fromUtf8( Protocol::Key::IsFocus )].toBool();
    auto minObjectCoordArray         = payload[QString::fromUtf8( Protocol::Key::MinObjectCoord )].toArray();
    objectInfo.minObjectCoord        = { minObjectCoordArray[0].toDouble(), minObjectCoordArray[1].toDouble(), minObjectCoordArray[2].toDouble() };
    auto maxObjectCoordArray         = payload[QString::fromUtf8( Protocol::Key::MaxObjectCoord )].toArray();
    objectInfo.maxObjectCoord        = { maxObjectCoordArray[0].toDouble(), maxObjectCoordArray[1].toDouble(), maxObjectCoordArray[2].toDouble() };
    auto minExternalCoordArray       = payload[QString::fromUtf8( Protocol::Key::MinExternalCoord )].toArray();
    objectInfo.minExternalCoord      = { minExternalCoordArray[0].toDouble(), minExternalCoordArray[1].toDouble(), minExternalCoordArray[2].toDouble() };
    auto maxExternalCoordArray       = payload[QString::fromUtf8( Protocol::Key::MaxExternalCoord )].toArray();
    objectInfo.maxExternalCoord      = { maxExternalCoordArray[0].toDouble(), maxExternalCoordArray[1].toDouble(), maxExternalCoordArray[2].toDouble() };

    // サーバポイントオブジェクト(ClientServer/In-Situ共通)
    objectInfo.tmpParticleLimit      = payload[QString::fromUtf8( Protocol::Key::TmpParticleLimit )].toInt();
    objectInfo.particleLimit         = payload[QString::fromUtf8( Protocol::Key::ParticleLimit )].toInt();
    objectInfo.isEnsemble            = payload.value( QString::fromUtf8( Protocol::Key::IsEnsemble ) ).toBool( false );
    // NOTE:(extraOpacityFactor)は一時的に無効にしています。必要になったら下記のコードの削除とextraOpacityFactorに関係するコードのコメント文を元に戻せば使えるはずです。
    // objectInfo.tmpExtraOpacityFactor = static_cast<float>( payload[QString::fromUtf8( Protocol::Key::TmpExtraOpacityFactor )].toDouble() );
    // objectInfo.extraOpacityFactor    = static_cast<float>( payload[QString::fromUtf8( Protocol::Key::ExtraOpacityFactor )].toDouble() );

    // サーバポイントオブジェクト(ClientServerのみ)
    objectInfo.numberOfVector        = payload[QString::fromUtf8( Protocol::Key::NumberOfVector )].toInt();
    objectInfo.numberOfElements      = payload[QString::fromUtf8( Protocol::Key::NumberOfElements )].toInt();
    objectInfo.numberOfSubvolume     = payload[QString::fromUtf8( Protocol::Key::NumberOfSubvolume)].toInt();
    objectInfo.numberOfNodes         = payload[QString::fromUtf8( Protocol::Key::NumberOfNodes )].toInt();
    objectInfo.elementType           = payload[QString::fromUtf8( Protocol::Key::ElementType )].toInt();
    objectInfo.fileType              = payload[QString::fromUtf8( Protocol::Key::FileType )].toInt();
    objectInfo.stepNumber            = payload[QString::fromUtf8( Protocol::Key::StepNumber )].toInt();
    objectInfo.tmpCoordinateX        = payload[QString::fromUtf8( Protocol::Key::TmpCoordinateX )].toString().toUtf8();
    objectInfo.coordinateX           = payload[QString::fromUtf8( Protocol::Key::CoordinateX )].toString().toUtf8();
    objectInfo.tmpCoordinateY        = payload[QString::fromUtf8( Protocol::Key::TmpCoordinateY )].toString().toUtf8();
    objectInfo.coordinateY           = payload[QString::fromUtf8( Protocol::Key::CoordinateY )].toString().toUtf8();
    objectInfo.tmpCoordinateZ        = payload[QString::fromUtf8( Protocol::Key::TmpCoordinateZ )].toString().toUtf8();
    objectInfo.coordinateZ           = payload[QString::fromUtf8( Protocol::Key::CoordinateZ )].toString().toUtf8();
    objectInfo.isExport              = payload[QString::fromUtf8( Protocol::Key::IsExport )].toBool();

    // テスクチャ無しポリゴン(.stlのみ) // FIXME:KVSMLPolygonObjectは不透明度のみ操作できるようにしたほうがいいかもしれません。
    auto tmpPolygonColorArray        = payload[QString::fromUtf8( Protocol::Key::TmpPolygonColor )].toArray();
    objectInfo.tmpPolygonColor       = kvs::RGBColor( tmpPolygonColorArray[0].toInt(), tmpPolygonColorArray[1].toInt(), tmpPolygonColorArray[2].toInt() );
    auto polygonColorArray           = payload[QString::fromUtf8( Protocol::Key::PolygonColor )].toArray();
    objectInfo.polygonColor          = kvs::RGBColor( polygonColorArray[0].toInt(), polygonColorArray[1].toInt(), polygonColorArray[2].toInt() );
    objectInfo.tmpPolygonOpacity     = static_cast<float>( payload[QString::fromUtf8( Protocol::Key::TmpPolygonOpacity )].toDouble() );
    objectInfo.polygonOpacity        = static_cast<float>( payload[QString::fromUtf8( Protocol::Key::PolygonOpacity )].toDouble() );

    addObjectInfoToModel( objectInfo, !fromMcp );

    // FIXME:ここで成分数のアップデートを行っていますが、適切な場所なのか不明です
    const bool isServerPointObject = ( objectInfo.format == ObjectInfoExtractor::ClientServerPointObject ) || ( objectInfo.format == ObjectInfoExtractor::InsituServerPointObject );
    if( isServerPointObject )
    {
        emit updateNumberOfVector( objectInfo.numberOfVector );
        emit updateIsEnsemble( objectInfo.isEnsemble );
    }
    if( completesMcpLoad ) applyMcpLoad();
}

// サーバからの削除通知を反映し、要求元への応答は要求 ID と UUID を照合する。
void ObjectEditor::onReceiveObjectDelete( const QJsonObject& payload )
{
    const auto uuid = payload.value( QString::fromUtf8( Protocol::Key::UUID ) ).toString();
    const auto requestId = payload.value( QString::fromUtf8( Protocol::Key::RequestId ) ).toString();
    const auto sharedFocusUuid = payload.value( QString::fromUtf8( Protocol::Key::FocusUUID ) ).toString();
    const auto deleted = payload.value( QString::fromUtf8( Protocol::Key::Deleted ) );

    if( !requestId.isEmpty() )
    {
        if( requestId != m_mcp_object_delete_request_id ) return;
        if( uuid != m_mcp_object_delete_uuid )
        {
            finishMCPObjectDelete( { {}, "object_delete_failed", "The server response did not match the requested UUID." } );
            return;
        }
        if( !payload.value( QString::fromUtf8( Protocol::Key::Status ) ).toBool() || !deleted.toBool() )
        {
            const auto message = payload.value( QString::fromUtf8( Protocol::Key::Message ) ).toString();
            finishMCPObjectDelete( { {}, "remote_object_delete_failed",
                message.isEmpty() ? QString( "The server did not confirm the object deletion." ) : message } );
            return;
        }
    }

    if( uuid.isEmpty() ) return;
    const int row = findObjectRow( uuid );
    if( row >= 0 ) removeObjectRow( row, deleted.toBool(), sharedFocusUuid );
    if( !requestId.isEmpty() ) finishMCPObjectDelete( confirmMCPObjectDelete( uuid ) );
}

void ObjectEditor::onUpdateObjectLatestTimeStep( const QJsonObject& payload )
{
    const QString kUpdateMaxTimeStep = QString::fromUtf8( Protocol::Key::UpdateMaxTimeStep );
    if( !payload.contains( kUpdateMaxTimeStep ) ) return;
    const QJsonValue v = payload.value( kUpdateMaxTimeStep );
    const int latest   = v.toInt();

    for( int row = 0; row < m_model->rowCount(); row++ )
    {
        QStandardItem* nameItem = m_model->item( row, 0 );
        if( !nameItem ) continue;

        QVariant var = nameItem->data( Qt::UserRole );
        if( !var.canConvert<ObjectInfoExtractor::ObjectInfo>() ) continue;

        auto info = var.value<ObjectInfoExtractor::ObjectInfo>();

        if( info.format == ObjectInfoExtractor::Format::InsituServerPointObject ||
            info.format == ObjectInfoExtractor::Format::ServerGlyphObject )
        {
            info.timeStep.second = std::max( info.timeStep.first, latest );
            nameItem->setData( QVariant::fromValue(info), Qt::UserRole );
        }
    }

    calculateTotalMinMaxTimeStep();
}

void ObjectEditor::onGlyphParameterUpdate()
{
    requestGlyphSameTimeStepReplace();
}

// Glyph オブジェクトの同一ステップ再生成を要求し、送信結果を返す。
bool ObjectEditor::requestGlyphSameTimeStepReplace()
{
    return sendNeedSameTimeStepReplacePatches(
        []( ObjectInfoExtractor::Format format )
        {
            return format == ObjectInfoExtractor::Format::ServerGlyphObject;
        } );
}

void ObjectEditor::onTransferFunctionUpdate()
{
    sendNeedSameTimeStepReplacePatches(
        []( ObjectInfoExtractor::Format format )
        {
            return ( format == ObjectInfoExtractor::Format::ClientServerPointObject ) ||
                   ( format == ObjectInfoExtractor::Format::InsituServerPointObject );
        } );
}

void ObjectEditor::onRequestDataAt( int requestTimeStep )
{
    onRequestDataAtWithId( requestTimeStep, {} );
}

// 通常のデータ要求と、照合 ID 付きの CS Glyph 更新を開始する。
void ObjectEditor::onRequestDataAtWithId( int requestTimeStep, const QString& requestId )
{
    // Keep an invalidated in-flight legacy request until both halves have drained.
    // The legacy server binary protocol carries a step, not a request identifier.
    if( m_pending_request_time_step >= 0 )
    {
        if( !requestId.isEmpty() )
            emit glyphRefreshFinished( requestId, -1, "data_request_in_progress", "Another time step data request is still in progress." );
        return;
    }
    if( m_model->rowCount() == 0 )
    {
        emit dataRequestDiscarded();
        if( !requestId.isEmpty() )
            emit glyphRefreshFinished( requestId, -1, "data_request_discarded", "The Glyph refresh dataset is unavailable." );
        return;
    }
    if( !requestId.isEmpty() )
    {
        if( !m_web_sockets->isConnected() )
        {
            emit dataRequestDiscarded();
            emit glyphRefreshFinished( requestId, -1, "server_disconnected", "The server disconnected during the Glyph refresh." );
            return;
        }
        if( *m_viz_mode != Viz::Mode::LocalClientAndServer && *m_viz_mode != Viz::Mode::RemoteClientAndServer )
        {
            emit dataRequestDiscarded();
            emit glyphRefreshFinished( requestId, -1, "data_request_discarded", "Glyph refresh requires CS mode." );
            return;
        }
    }
    m_glyph_refresh_request_id = requestId;
    m_pending_request_time_step = requestTimeStep;
    m_request_generation = m_data_generation;
    const auto requestSerial = ++m_request_serial;
    m_is_waiting_local_request = *m_viz_mode == Viz::Mode::Local ||
                                *m_viz_mode == Viz::Mode::LocalClientAndServer;
    m_is_waiting_server_request = *m_viz_mode != Viz::Mode::Local && m_web_sockets->isConnected();
    if( !m_is_waiting_local_request && !m_is_waiting_server_request )
    {
        m_pending_request_time_step = -1;
        emit dataRequestDiscarded();
        return;
    }
    switch( *m_viz_mode )
    {
    case Viz::Mode::Local:
    {
        Worker* worker = new Worker( m_model, m_screen, requestTimeStep, m_result_min_object_coords, m_result_max_object_coords, false );
        QThread* thread = new QThread;

        worker->moveToThread( thread );

        connect( thread, &QThread::started , worker, &Worker::process );
        connect( worker, &Worker::done     , thread, &QThread::quit );
        connect( worker, &Worker::done     , worker, &Worker::deleteLater );
        connect( thread, &QThread::finished, thread, &QThread::deleteLater );
        connect( worker, &Worker::objectsImported, this,
            [this, requestTimeStep, requestSerial]( const QVariantList& results )
            {
                if( requestSerial != m_request_serial || m_request_generation != m_data_generation )
                {
                    for( const auto& value : results ) delete value.value<ObjectInfoExtractor::ObjectInfo>().object;
                    if( requestSerial == m_request_serial ) completeLocalDataRequest( requestTimeStep );
                    return;
                }
                applyImportedObjects( results );
                completeLocalDataRequest( requestTimeStep );
            }, Qt::QueuedConnection );

        thread->start();
        break;
    }
    case Viz::Mode::LocalClientAndServer:
    {
        beginHybridDataRequest( requestTimeStep );
        break;
    }
    case Viz::Mode::RemoteClientAndServer:
    case Viz::Mode::RemoteInSitu:
    {
        requestServerDataAt( requestTimeStep );
        break;
    }
    default:
        break;
    }
}

void ObjectEditor::onLoadParameter( const QString& filePath )
{
    qDebug() << __FILE__ << ":" << __func__ << ":" << filePath;
}

void ObjectEditor::onSaveParameter( const QString& filePath )
{
    qDebug() << __FILE__ << ":" << __func__ << ":" << filePath;
}

void ObjectEditor::setWidgetsVisible( const QList<QWidget*>& widgets, const bool visible )
{
    for( auto* w : widgets ) w->setVisible( visible );
}

void ObjectEditor::updateUI( const QModelIndex& index )
{
    if( !index.isValid() ) return;

    const QModelIndex nameIndex = index.sibling( index.row(), 0 );
    const QVariant var = nameIndex.data( Qt::UserRole );
    if( !var.canConvert<ObjectInfoExtractor::ObjectInfo>() ) return;

    const ObjectInfoExtractor::ObjectInfo info = var.value<ObjectInfoExtractor::ObjectInfo>();

    // 全オブジェクト共通
    ui->nameLineEdit             ->setText( QString::fromUtf8( info.name.c_str() ) );
    ui->directoryLineEdit        ->setText( QString::fromUtf8( info.directory.c_str() ) );
    ui->formatLineEdit           ->setText( QString::fromUtf8( ObjectInfoExtractor::formatToString( info.format ) ) );
    ui->timeStepMinLineEdit      ->setText( QString::number( info.timeStep.first ) );
    ui->timeStepMaxLineEdit      ->setText( QString::number( info.timeStep.second ) );
    ui->focusCheckBox            ->setChecked( info.tmpIsFocus );
    ui->minObjectXCoordLineEdit  ->setText( QString::number( info.minObjectCoord.x() ) );
    ui->minObjectYCoordLineEdit  ->setText( QString::number( info.minObjectCoord.y() ) );
    ui->minObjectZCoordLineEdit  ->setText( QString::number( info.minObjectCoord.z() ) );
    ui->maxObjectXCoordLineEdit  ->setText( QString::number( info.maxObjectCoord.x() ) );
    ui->maxObjectYCoordLineEdit  ->setText( QString::number( info.maxObjectCoord.y() ) );
    ui->maxObjectZCoordLineEdit  ->setText( QString::number( info.maxObjectCoord.z() ) );
    ui->minExternalXCoordLineEdit->setText( QString::number( info.minExternalCoord.x() ) );
    ui->minExternalYCoordLineEdit->setText( QString::number( info.minExternalCoord.y() ) );
    ui->minExternalZCoordLineEdit->setText( QString::number( info.minExternalCoord.z() ) );
    ui->maxExternalXCoordLineEdit->setText( QString::number( info.maxExternalCoord.x() ) );
    ui->maxExternalYCoordLineEdit->setText( QString::number( info.maxExternalCoord.y() ) );
    ui->maxExternalZCoordLineEdit->setText( QString::number( info.maxExternalCoord.z() ) );

    // サーバポイントオブジェクト(ClientServer/In-Situ共通)
    ui->particleLimitSpinBox            ->setValue( info.tmpParticleLimit );
    // NOTE:(extraOpacityFactor)は一時的に無効にしています。必要になったら下記のコードの削除とextraOpacityFactorに関係するコードのコメント文を元に戻せば使えるはずです。
    // ui->extraOpacityFactorDoubleSpinBox ->setValue( info.tmpExtraOpacityFactor );

    // サーバポイントオブジェクト(ClientServerのみ)
    ui->numberOfVectorLineEdit   ->setText( QString::number( info.numberOfVector ) );
    ui->numberOfElementsLineEdit ->setText( QString::number( info.numberOfElements ) );
    ui->numberOfSubvolumeLineEdit->setText( QString::number( info.numberOfSubvolume ) );
    ui->numberOfNodesLineEdit    ->setText( QString::number( info.numberOfNodes ) );
    ui->elementTypeLineEdit      ->setText( QString::number( info.elementType ) );
    ui->fileTypeLineEdit         ->setText( QString::number( info.fileType ) );
    ui->stepNumberLineEdit       ->setText( QString::number( info.stepNumber ) );
    ui->coordinateXLineEdit      ->setText( QString::fromUtf8( info.tmpCoordinateX ) );
    ui->coordinateYLineEdit      ->setText( QString::fromUtf8( info.tmpCoordinateY ) );
    ui->coordinateZLineEdit      ->setText( QString::fromUtf8( info.tmpCoordinateZ ) );
    ui->exportPushButton         ->setChecked( info.isExport );

    // テスクチャ無しポリゴン(.stlのみ) // FIXME:KVSMLPolygonObjectは不透明度のみ操作できるようにしたほうがいいかもしれません。
    QPalette palette = ui->colorClickableLabel->palette();
    palette.setColor( QPalette::Window, QColor( info.tmpPolygonColor.r(), info.tmpPolygonColor.g(), info.tmpPolygonColor.b() ) );
    ui->colorClickableLabel      ->setPalette( palette );
    ui->opacityDoubleSpinBox     ->setValue( info.tmpPolygonOpacity );

    // NOTE:info.formatに応じて各ウィジェットグループの表示/非表示を切り替える
    bool isObject                  = false;
    bool isCommonServerObject      = false;
    bool isClientServerObject      = false;
    bool isNonTexturePolygonObject = false;

    static const std::map<ObjectInfoExtractor::Format, std::tuple<bool,bool,bool,bool>> formatFlags =
        {
         { ObjectInfoExtractor::Format::Unknown,                   { false, false, false, false } },
         { ObjectInfoExtractor::Format::ClientServerPointObject,   { true,  true,  true,  false } },
         { ObjectInfoExtractor::Format::InsituServerPointObject,   { true,  true,  false, false } },
         { ObjectInfoExtractor::Format::ServerGlyphObject,         { true,  false, false, false } },
         { ObjectInfoExtractor::Format::PointObjectKVSML,          { true,  false, false, false } },
         { ObjectInfoExtractor::Format::PointObjectLAS,            { true,  false, false, false } },
         { ObjectInfoExtractor::Format::PointObjectPTS,            { true,  false, false, false } },
         { ObjectInfoExtractor::Format::PolygonObjectKVSML,        { true,  false, false, true  } },
         { ObjectInfoExtractor::Format::PolygonObjectSTL,          { true,  false, false, true  } },
         { ObjectInfoExtractor::Format::PolygonObject3DS,          { true,  false, false, false } },
         { ObjectInfoExtractor::Format::PolygonObjectFBX,          { true,  false, false, false } },
         { ObjectInfoExtractor::Format::LineObjectKVSML,           { true,  false, false, false } },
         };

    auto it = formatFlags.find( info.format );
    if( it != formatFlags.end() )
    {
        std::tie( isObject, isCommonServerObject, isClientServerObject, isNonTexturePolygonObject ) = it->second;
    }

    setWidgetsVisible( m_group_common_object_widgets             , isObject );
    setWidgetsVisible( m_group_common_server_point_object_widgets, isCommonServerObject );
    setWidgetsVisible( m_group_client_server_point_object_widgets, isClientServerObject );
    setWidgetsVisible( m_group_nontexture_polygon_object_widgets , isNonTexturePolygonObject );
}

void ObjectEditor::onSelectionChanged( const QItemSelection &selected, const QItemSelection &deselected )
{
    Q_UNUSED( deselected );

    const auto indexes = selected.indexes();
    if( indexes.isEmpty() ) return;

    updateUI( indexes.first() );
}

template<typename F>
void ObjectEditor::updateSelectedObjectInfoParameter( F func )
{
    const QModelIndexList selectedIndexes = ui->treeView->selectionModel()->selectedIndexes();
    if( selectedIndexes.isEmpty() ) return;

    QModelIndex index = selectedIndexes.first();
    index = index.sibling( index.row(), 0 );

    const QVariant var = index.data( Qt::UserRole );
    if( !var.canConvert<ObjectInfoExtractor::ObjectInfo>() ) return;

    auto info = var.value<ObjectInfoExtractor::ObjectInfo>();
    func( info );

    m_model->setData( index, QVariant::fromValue( info ), Qt::UserRole );
}

void ObjectEditor::addObjectInfoToModel( ObjectInfoExtractor::ObjectInfo& objectInfo, bool applyFocus )
{
    // NOTE:最初に追加されるオブジェクトはフォーカス対象になる
    if( m_model->rowCount() == 0 ) objectInfo.tmpIsFocus = true;

    QList<QStandardItem*> rowItems;
    auto nameItem         = new QStandardItem( QString::fromUtf8( objectInfo.name ) );
    auto formatItem       = new QStandardItem( QString::fromUtf8( ObjectInfoExtractor::formatToString( objectInfo.format ) ) );
    auto displayItem      = new QStandardItem( "" );
    auto keepInitialItem  = new QStandardItem( "" );
    auto keepFinalItem    = new QStandardItem( "" );

    // NOTE:アイテム名等の編集を無効にする
    nameItem        ->setEditable( false );
    formatItem      ->setEditable( false );
    displayItem     ->setEditable( false );
    keepInitialItem ->setEditable( false );
    keepFinalItem   ->setEditable( false );

    // NOTE:display,keepInitial,keepFinalのチェックボックス有効にする。
    displayItem     ->setCheckable( true );
    keepInitialItem ->setCheckable( true );
    keepFinalItem   ->setCheckable( true );

    // NOTE:操作権限がない場合はチェックボックスを操作不可にする
    if( !m_is_operator )
    {
        displayItem    ->setEnabled( false );
        keepInitialItem->setEnabled( false );
        keepFinalItem  ->setEnabled( false );
    }

    // NOTE:boolからQt::CheckStateに変換
    displayItem     ->setCheckState( objectInfo.tmpIsDisplay     ? Qt::Checked : Qt::Unchecked );
    keepInitialItem ->setCheckState( objectInfo.tmpIsKeepInitial ? Qt::Checked : Qt::Unchecked );
    keepFinalItem   ->setCheckState( objectInfo.tmpIsKeepFinal   ? Qt::Checked : Qt::Unchecked );

    QVariant var;
    var.setValue( objectInfo );
    nameItem->setData( var, Qt::UserRole );

    rowItems << nameItem << formatItem << displayItem << keepInitialItem << keepFinalItem;
    m_model->appendRow( rowItems );

    QModelIndex index = m_model->indexFromItem( rowItems.first() );
    ui->treeView->setCurrentIndex( index );

    calculateTotalMinMaxTimeStep();

    if( applyFocus && objectInfo.tmpIsFocus ) { onApply(); }
}

void ObjectEditor::calculateTotalMinMaxTimeStep()
{
    int totalMin = std::numeric_limits<int>::max();
    int totalMax = std::numeric_limits<int>::min();

    for( int row = 0; row < m_model->rowCount(); row++ )
    {
        QStandardItem* nameItem = m_model->item( row, 0 ); // NOTE:ObjectInfoが格納されている列
        if( !nameItem ) continue;

        QVariant var = nameItem->data( Qt::UserRole );
        if( !var.canConvert<ObjectInfoExtractor::ObjectInfo>() ) continue;

        ObjectInfoExtractor::ObjectInfo info = var.value<ObjectInfoExtractor::ObjectInfo>();

        totalMin = std::min( totalMin, info.timeStep.first );
        totalMax = std::max( totalMax, info.timeStep.second );
    }

    bool isSingleObject = false; // NOTE:登録されているオブジェクトが1つのみの場合を判別する
    if( m_model->rowCount() == 1 ) isSingleObject = true;
    emit updateTotalTimeStepRange( totalMin, totalMax, isSingleObject );
}

bool ObjectEditor::sendNeedSameTimeStepReplacePatches( const std::function<bool( ObjectInfoExtractor::Format )>& isTargetFormat )
{
    if( !( *m_viz_mode == Viz::Mode::LocalClientAndServer  ||
          *m_viz_mode == Viz::Mode::RemoteClientAndServer ||
          *m_viz_mode == Viz::Mode::RemoteInSitu ) ||
        !m_web_sockets->isConnected() )
    {
        return false;
    }

    QJsonArray patchArray;

    const int rows = m_model->rowCount();
    for( int row = 0; row < rows; ++row )
    {
        QStandardItem* nameItem = m_model->item( row, 0 );
        if( !nameItem ) { continue; }

        const QVariant var = nameItem->data( Qt::UserRole );
        if( !var.canConvert<ObjectInfoExtractor::ObjectInfo>() ) { continue; }

        auto objectInfo = var.value<ObjectInfoExtractor::ObjectInfo>();

        if( !isTargetFormat( objectInfo.format ) ) { continue; }

        objectInfo.needSameTimeStepReplace = true;
        nameItem->setData( QVariant::fromValue( objectInfo ), Qt::UserRole );

        QJsonObject patch;
        patch[ QString::fromUtf8( Protocol::Key::UUID ) ] = QString::fromUtf8( objectInfo.uuid );
        patch[ QString::fromUtf8( Protocol::Key::NeedSameTimeStepReplace ) ] = true;
        patchArray.append( patch );
    }

    if( patchArray.isEmpty() ) { return true; }

    QJsonObject msg;
    msg[ QString::fromUtf8( Protocol::Key::Event ) ]   = QString::fromUtf8( Protocol::Events::ServerSideSameTimeStepReplace );
    msg[ QString::fromUtf8( Protocol::Key::Objects ) ] = patchArray;

    return m_web_sockets->text()->sendTextMessage( QJsonDocument( msg ).toJson( QJsonDocument::Compact ) ) > 0;
}

void ObjectEditor::updateVisibility( int requestTimeStep )
{
    for( int row = 0; row < m_model->rowCount(); row++ )
    {
        QStandardItem* item = m_model->item( row, 0 );
        if( !item ) continue;

        QVariant var = item->data( Qt::UserRole );
        if( !var.canConvert<ObjectInfoExtractor::ObjectInfo>() ) continue;

        ObjectInfoExtractor::ObjectInfo info = var.value<ObjectInfoExtractor::ObjectInfo>();

        if( info.isDisplay )
        {
            const int resultTimeStep = ObjectDisplayTimeStep( info, requestTimeStep );

            if( resultTimeStep != -1 )
            {
                if( resultTimeStep == info.currentImportedTimeStep )
                {
                    if( info.needSameTimeStepReplace == false )
                    {
                        if( info.objectID.first != -1 && info.objectID.second != -1 )
                        {
                            m_screen->scene()->object( info.objectID.first )->show();
                        }
                    }
                    else
                    {
                        info.needSameTimeStepReplace = false;
                    }
                }
                else
                {
                    info.needSameTimeStepReplace = false;
                }

                QVariant newVar;
                newVar.setValue( info );
                item->setData( newVar, Qt::UserRole );
            }
            else
            {
                if( info.objectID.first == -1 && info.objectID.second == -1 ) // 一度も登録されてない場合
                {
                }
                else // 登録されている場合
                {
                    if( info.objectID.first != -1 && info.objectID.second != -1 )
                    {
                        m_screen->scene()->object( info.objectID.first )->hide();
                    }
                }
            }
        }
        else
        {
            if( info.objectID.first == -1 && info.objectID.second == -1 ) // 一度も登録されてない場合
            {

            }
            else // 登録されている場合
            {
                if( info.objectID.first != -1 && info.objectID.second != -1 )
                {
                    m_screen->scene()->object( info.objectID.first )->hide();
                }
            }
        }
    }
}

void ObjectEditor::registerObject( ObjectInfoExtractor::ObjectInfo& info )
{
    std::unique_ptr<kvs::glsl::ParticleBasedRenderer> particleBasedRenderer;
    std::unique_ptr<kvs::StochasticPolygonRenderer> stochasticPolygonRenderer;
    std::unique_ptr<kvs::StochasticLineRenderer> stochasticLineRenderer;
    std::unique_ptr<kvs::StochasticTexturedPolygonRenderer> stochasticTexturedPolygonRenderer;

#ifdef OPENXR_SCREEN
    const kvs::Xform initialXform
        (
            kvs::Mat4(
                1, 0, 0, 0 ,
                0, 1, 0, 0 ,
                0, 0, 1, 12,
                0, 0, 0, 1
                )
            );
    kvs::Vec3 translationOffset = m_screen->scene()->camera()->xform().translation() - initialXform.translation();
#endif

    switch( info.format )
    {
    case ObjectInfoExtractor::ClientServerPointObject:
    case ObjectInfoExtractor::InsituServerPointObject:
        particleBasedRenderer = std::make_unique<kvs::glsl::ParticleBasedRenderer>();
        particleBasedRenderer.get()->enableShuffle();
#ifdef OPENXR_SCREEN
        particleBasedRenderer.get()->setTranslationOffset( translationOffset );
        particleBasedRenderer.get()->setObjectDepth( m_screen->scene()->objectManager()->xform().scaling().z() / m_screen->scene()->camera()->xform().scaling().z() );
#endif
        emit shading( particleBasedRenderer.get() );
        info.objectID = m_screen->registerObject( info.object, particleBasedRenderer.release() );
        break;
    case ObjectInfoExtractor::ServerGlyphObject:
        stochasticPolygonRenderer = std::make_unique<kvs::StochasticPolygonRenderer>();
        emit shading( stochasticPolygonRenderer.get() );
        info.objectID = m_screen->registerObject( info.object, stochasticPolygonRenderer.release() );
        break;
    case ObjectInfoExtractor::PointObjectKVSML:
    case ObjectInfoExtractor::PointObjectLAS:
    case ObjectInfoExtractor::PointObjectPTS:
        particleBasedRenderer = std::make_unique<kvs::glsl::ParticleBasedRenderer>();
        particleBasedRenderer.get()->enableShuffle();
#ifdef OPENXR_SCREEN
        particleBasedRenderer.get()->setTranslationOffset( translationOffset );
        particleBasedRenderer.get()->setObjectDepth( m_screen->scene()->objectManager()->xform().scaling().z() / m_screen->scene()->camera()->xform().scaling().z() );
#endif
        emit shading( particleBasedRenderer.get() );
        info.objectID = m_screen->registerObject( info.object, particleBasedRenderer.release() );
        break;
    case ObjectInfoExtractor::PolygonObjectKVSML:
    case ObjectInfoExtractor::PolygonObjectSTL:
        stochasticPolygonRenderer = std::make_unique<kvs::StochasticPolygonRenderer>();
        emit shading( stochasticPolygonRenderer.get() );
        info.objectID = m_screen->registerObject( info.object, stochasticPolygonRenderer.release() );
        break;
#ifdef ASSIMP
    case ObjectInfoExtractor::PolygonObject3DS:
    case ObjectInfoExtractor::PolygonObjectFBX:
        stochasticTexturedPolygonRenderer = std::make_unique<kvs::StochasticTexturedPolygonRenderer>();
        emit shading( stochasticTexturedPolygonRenderer.get() );
        info.objectID = m_screen->registerObject( info.object, stochasticTexturedPolygonRenderer.release() );
        break;
#endif
    case ObjectInfoExtractor::LineObjectKVSML:
        stochasticLineRenderer = std::make_unique<kvs::StochasticLineRenderer>();
        emit shading( stochasticLineRenderer.get() );
        info.objectID = m_screen->registerObject( info.object, stochasticLineRenderer.release() );
        break;
    default:
        return;
    }
    m_registered_time_steps.insert( info.objectID.first, info.currentImportedTimeStep );
}

void ObjectEditor::replaceObject( ObjectInfoExtractor::ObjectInfo& info )
{
    std::unique_ptr<kvs::StochasticPolygonRenderer> stochasticPolygonRenderer;

    switch( info.format )
    {
    case ObjectInfoExtractor::ClientServerPointObject:
    case ObjectInfoExtractor::InsituServerPointObject:
        m_screen->scene()->replaceObject( info.objectID.first, info.object );
        break;
    case ObjectInfoExtractor::ServerGlyphObject:
        stochasticPolygonRenderer = std::make_unique<kvs::StochasticPolygonRenderer>();
        emit shading( stochasticPolygonRenderer.get() );
        m_screen->scene()->replaceObject( info.objectID.first, info.object );
        m_screen->scene()->replaceRenderer( info.objectID.second, stochasticPolygonRenderer.release() );
        break;
    case ObjectInfoExtractor::PointObjectKVSML:
    case ObjectInfoExtractor::PointObjectLAS:
    case ObjectInfoExtractor::PointObjectPTS:
        m_screen->scene()->replaceObject( info.objectID.first, info.object );
        break;
    case ObjectInfoExtractor::PolygonObjectKVSML:
    case ObjectInfoExtractor::PolygonObjectSTL:
        m_screen->scene()->replaceObject( info.objectID.first, info.object );
        replacePolygonRenderer( info.objectID.second );
        break;
#ifdef ASSIMP
    case ObjectInfoExtractor::PolygonObject3DS:
    case ObjectInfoExtractor::PolygonObjectFBX:
        m_screen->scene()->replaceObject( info.objectID.first, info.object );
        break;
#endif
    case ObjectInfoExtractor::LineObjectKVSML:
        m_screen->scene()->replaceObject( info.objectID.first, info.object );
        break;
    default:
        return;
    }
    m_registered_time_steps.insert( info.objectID.first, info.currentImportedTimeStep );
}

// ポリゴン用レンダラーを更新し、次の描画で色や不透明度を含む描画データを再構築させる。
void ObjectEditor::replacePolygonRenderer( const int rendererId )
{
    auto renderer = std::make_unique<kvs::StochasticPolygonRenderer>();
    emit shading( renderer.get() );
    m_screen->scene()->replaceRenderer( rendererId, renderer.release() );
}

void ObjectEditor::exportPointObject( const ObjectInfoExtractor::ObjectInfo& info, int requestTimeStep )
{
    if( !info.isExport ) { return; }

    if( info.format != ObjectInfoExtractor::Format::ClientServerPointObject &&
        info.format != ObjectInfoExtractor::Format::InsituServerPointObject )
    {
        return;
    }

    auto* pointObject = static_cast<kvs::PointObject*>( info.object );
    if( !pointObject ) { return; }

    const QString exportDir = QString::fromStdString( info.exportFilePath );
    if( exportDir.isEmpty() ) return;

    const QString fullPath =
        exportDir + "/" +
        QString::fromStdString( info.name ) + "_" +
        QString( "%1" ).arg( requestTimeStep, 5, 10, QChar( '0' ) ) +
        ".kvsml";

    if( QFileInfo( fullPath ).exists() ) { return; }

    kvs::KVSMLPointObject* kvsml = new kvs::PointExporter<kvs::KVSMLPointObject>( pointObject );

    if( !kvsml ) return;

    kvsml->setWritingDataTypeToExternalBinary();
    kvsml->write( toNativePath( fullPath.toStdString() ) );
    delete kvsml;
}

void ObjectEditor::requestServerDataAt( const int requestTimeStep )
{
    if( !m_web_sockets->isConnected() ) return;

    QJsonArray resultMinObjectCoords;
    resultMinObjectCoords.append( m_result_min_object_coords.x() );
    resultMinObjectCoords.append( m_result_min_object_coords.y() );
    resultMinObjectCoords.append( m_result_min_object_coords.z() );

    QJsonArray resultMaxObjectCoords;
    resultMaxObjectCoords.append( m_result_max_object_coords.x() );
    resultMaxObjectCoords.append( m_result_max_object_coords.y() );
    resultMaxObjectCoords.append( m_result_max_object_coords.z() );

    QJsonObject request;
    request[QString::fromUtf8( Protocol::Key::Event )] = QString::fromUtf8( Protocol::Events::RequestDataAt );
    request[QString::fromUtf8( Protocol::Key::TimeStep )] = requestTimeStep;
    request[QString::fromUtf8( Protocol::Key::ResultMinObjectCoords )] = resultMinObjectCoords;
    request[QString::fromUtf8( Protocol::Key::ResultMaxObjectCoords )] = resultMaxObjectCoords;
    if( !m_glyph_refresh_request_id.isEmpty() )
        request[QString::fromUtf8( Protocol::Key::RequestId )] = m_glyph_refresh_request_id;

    qDebug() << "[Client][ObjectEditor] send RequestDataAt timestep =" << requestTimeStep
             << "text connected =" << m_web_sockets->text()->isValid()
             << "binary connected =" << m_web_sockets->binary()->isValid();
    const auto sent = m_web_sockets->text()->sendTextMessage( QJsonDocument( request ).toJson( QJsonDocument::Compact ) );
    if( sent <= 0 && !m_glyph_refresh_request_id.isEmpty() )
        failGlyphRefresh( m_glyph_refresh_request_id, "data_request_discarded", "Could not send the Glyph refresh request." );
}

void ObjectEditor::beginHybridDataRequest( const int requestTimeStep )
{
    m_pending_request_time_step = requestTimeStep;
    m_is_waiting_local_request = true;
    m_is_waiting_server_request = m_web_sockets->isConnected();
    const auto requestSerial = m_request_serial;

    Worker* worker = new Worker( m_model, m_screen, requestTimeStep, m_result_min_object_coords, m_result_max_object_coords, true );
    QThread* thread = new QThread;

    worker->moveToThread( thread );

    connect( thread, &QThread::started , worker, &Worker::process );
    connect( worker, &Worker::done     , thread, &QThread::quit );
    connect( worker, &Worker::done     , worker, &Worker::deleteLater );
    connect( thread, &QThread::finished, thread, &QThread::deleteLater );
    connect( worker, &Worker::objectsImported, this,
        [this, requestTimeStep, requestSerial]( const QVariantList& results )
        {
            if( requestSerial != m_request_serial || m_request_generation != m_data_generation )
            {
                for( const auto& value : results ) delete value.value<ObjectInfoExtractor::ObjectInfo>().object;
                if( requestSerial == m_request_serial ) completeLocalDataRequest( requestTimeStep );
                return;
            }
            applyImportedObjects( results );
            completeLocalDataRequest( requestTimeStep );
        }, Qt::QueuedConnection );

    thread->start();
    if( m_is_waiting_server_request )
    {
        requestServerDataAt( requestTimeStep );
    }
}

void ObjectEditor::applyImportedObjects( const QVariantList& results )
{
    Q_ASSERT( QThread::currentThread() == thread() );
    for( const auto& value : results )
    {
        const auto imported = value.value<ObjectInfoExtractor::ObjectInfo>();
        bool found = false;
        for( int row = 0; row < m_model->rowCount(); ++row )
        {
            auto* item = m_model->item( row, 0 );
            if( !item ) continue;
            const auto current = item->data( Qt::UserRole );
            if( !current.canConvert<ObjectInfoExtractor::ObjectInfo>() ) continue;
            auto info = current.value<ObjectInfoExtractor::ObjectInfo>();
            if( info.uuid != imported.uuid ) continue;
            // Keep GUI-side settings that changed during import; only the
            // imported payload and its timestep belong to the worker result.
            info.object = imported.object;
            info.currentImportedTimeStep = imported.currentImportedTimeStep;
            item->setData( QVariant::fromValue( info ), Qt::UserRole );
            found = true;
            break;
        }
        if( !found ) delete imported.object; // Dataset removed while importing.
    }
}

void ObjectEditor::completeLocalDataRequest( const int requestTimeStep )
{
    if( m_pending_request_time_step != requestTimeStep || !m_is_waiting_local_request ) return;
    if( m_request_generation == m_data_generation )
    {
        dataRequestComplete( requestTimeStep, false, true, *m_viz_mode == Viz::Mode::Local );
    }
    m_is_waiting_local_request = false;
    finishDataRequest();
}

void ObjectEditor::completeServerDataRequest( const int requestTimeStep )
{
    if( m_pending_request_time_step != requestTimeStep || !m_is_waiting_server_request ) return;
    if( m_request_generation == m_data_generation )
    {
        dataRequestComplete( requestTimeStep, false, false, true );
    }
    m_is_waiting_server_request = false;
    finishDataRequest();
}

void ObjectEditor::invalidateDataRequests()
{
    ++m_data_generation;
    m_scene_time_step = -1;
    m_registered_time_steps.clear();
    m_server_polygon_colors_to_confirm.clear();
    m_server_polygon_opacities_to_confirm.clear();
    finishMCPObjectOpacity( { {}, "object_apply_failed", "The objects changed while the opacity update was pending." } );
    // Do not clear pending flags: an old server reply has no request ID, so
    // drain it before allowing a new request, even if its step is identical.
    emit allDataRemoved();
}

void ObjectEditor::finishDataRequest()
{
    if( m_pending_request_time_step < 0 || m_is_waiting_local_request || m_is_waiting_server_request ) return;
    const int step = m_pending_request_time_step;
    const auto requestId = m_glyph_refresh_request_id;
    m_glyph_refresh_request_id.clear();
    m_pending_request_time_step = -1;
    if( m_request_generation == m_data_generation && m_model->rowCount() > 0 )
    {
        emit dataRequestCompleted( step );
        if( !requestId.isEmpty() ) emit glyphRefreshFinished( requestId, step, {}, {} );
    }
    else
    {
        emit dataRequestDiscarded();
        if( !requestId.isEmpty() )
            emit glyphRefreshFinished( requestId, -1, "data_request_discarded", "The Glyph refresh dataset changed." );
    }
}

void ObjectEditor::dataRequestComplete(
    const int requestTimeStep,
    const bool notifyCompletion,
    const bool processLocalObjects,
    const bool processServerObjects )
{
    m_scene_time_step = requestTimeStep;
    updateVisibility( requestTimeStep );

    for( int row = 0; row < m_model->rowCount(); row++ )
    {
        QStandardItem* item = m_model->item( row, 0 ); // UserRoleにObjectInfoが格納されている列
        if( !item ) continue;

        QVariant var = item->data( Qt::UserRole );
        if( !var.canConvert<ObjectInfoExtractor::ObjectInfo>() ) continue;

        ObjectInfoExtractor::ObjectInfo info = var.value<ObjectInfoExtractor::ObjectInfo>();
        const bool isServerManagedObject = IsServerManagedObject( *m_viz_mode, info.format );

        if( ( isServerManagedObject && !processServerObjects ) ||
            ( !isServerManagedObject && !processLocalObjects ) )
        {
            continue;
        }

        if( info.object != nullptr )
        {
            // 読み込み中の色や不透明度の変更が、古い読み込み結果で上書きされないようにする。
            if( SupportsPolygonAppearance( info.format ) )
            {
                const auto uuid = QString::fromUtf8( info.uuid );
                auto* polygon = static_cast<kvs::PolygonObject*>( info.object );
                if( HasPolygonColor( *polygon, info.polygonColor ) )
                    m_server_polygon_colors_to_confirm.remove( uuid );
                else if( !isServerManagedObject || m_server_polygon_colors_to_confirm.contains( uuid ) )
                    polygon->setColor( info.polygonColor );

                const auto opacity = static_cast<kvs::UInt8>( info.polygonOpacity * 255 );
                if( HasPolygonOpacity( *polygon, opacity ) )
                    m_server_polygon_opacities_to_confirm.remove( uuid );
                else if( !isServerManagedObject || m_server_polygon_opacities_to_confirm.contains( uuid ) )
                    polygon->setOpacity( opacity );
            }

            // データ要求後に Focus が変わった場合も、登録時点の表示座標範囲を使う。
            if( m_pending_request_time_step == requestTimeStep )
            {
                info.object->setMinMaxObjectCoords( m_result_min_object_coords, m_result_max_object_coords );
                info.object->setMinMaxExternalCoords( m_result_min_object_coords, m_result_max_object_coords );
            }
            // 読み込み中に設定が変わっても、到着したデータは適用済みの表示設定に従う。
            if( !info.isDisplay ||
                ( requestTimeStep < info.timeStep.first &&
                  ( !info.isKeepInitial || info.currentImportedTimeStep != info.timeStep.first ) ) ||
                ( requestTimeStep > info.timeStep.second &&
                  ( !info.isKeepFinal || info.currentImportedTimeStep != info.timeStep.second ) ) )
                info.object->hide();
            info.object->setXform( m_screen->scene()->objectManager()->xform() );
            if( info.objectID.first == -1 && info.objectID.second == -1 )
            {
                registerObject( info );
            }
            else
            {
                replaceObject( info );
            }

            exportPointObject( info, requestTimeStep );
        }
        QVariant newVar;
        newVar.setValue( info );
        item->setData( newVar, Qt::UserRole );
    }

    if( notifyCompletion )
    {
        emit dataRequestCompleted( requestTimeStep );
    }
    m_screen->update();
}

void ObjectEditor::onFocusCheckBoxToggled( bool checked )
{
    updateSelectedObjectInfoParameter( [checked]( auto &info )
                                      {
                                          info.tmpIsFocus = checked;
                                      } );
}

void ObjectEditor::onParticleLimitSpinBoxValueChanged( int value )
{
    updateSelectedObjectInfoParameter( [value]( auto &info )
                                      {
                                          info.tmpParticleLimit = value;
                                      } );
}

void ObjectEditor::onExtraOpacityFactorDoubleSpinBoxValueChanged( double value )
{
    updateSelectedObjectInfoParameter( [value]( auto &info )
                                      {
                                          info.tmpExtraOpacityFactor = value;
                                      } );
}

void ObjectEditor::onCoordinateLineEditTextChanged()
{
    updateSelectedObjectInfoParameter( [this] ( auto &info )
                                      {
                                          info.tmpCoordinateX = ui->coordinateXLineEdit->text().toUtf8().constData();
                                          info.tmpCoordinateY = ui->coordinateYLineEdit->text().toUtf8().constData();
                                          info.tmpCoordinateZ = ui->coordinateZLineEdit->text().toUtf8().constData();
                                      } );
}

void ObjectEditor::onExportButtonClicked()
{
    const auto selectedIndexes = ui->treeView->selectionModel()->selectedIndexes();
    if( selectedIndexes.isEmpty() ) return;

    const auto selected = selectedIndexes.first();
    const QPersistentModelIndex index( selected.sibling( selected.row(), 0 ) );
    if( !ui->exportPushButton->isChecked() )
    {
        applyObjectExport( index, {} );
        return;
    }

    ui->exportPushButton->setChecked( index.data( Qt::UserRole ).value<ObjectInfoExtractor::ObjectInfo>().isExport );
    const QString exportDirPath = QFileDialog::getExistingDirectory(
        this,
        tr( "Select Export Directory" ),
        QDir::homePath(),
        QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks
        );

    // キャンセルされた場合
    if( exportDirPath.isEmpty() ) return;

    // 正常に選択された場合
    applyObjectExport( index, exportDirPath );
}

// 対象行の Export 設定を更新し、モデルに保存された値と選択行のボタンを同期する。
bool ObjectEditor::applyObjectExport( const QModelIndex& index, const QString& outputDirectory )
{
    const auto value = index.data( Qt::UserRole );
    if( !value.canConvert<ObjectInfoExtractor::ObjectInfo>() ) return false;

    auto info = value.value<ObjectInfoExtractor::ObjectInfo>();
    if( info.format != ObjectInfoExtractor::ClientServerPointObject ) return false;

    info.isExport = !outputDirectory.isEmpty();
    info.exportFilePath = outputDirectory.toStdString();
    if( !m_model->setData( index, QVariant::fromValue( info ), Qt::UserRole ) ) return false;

    const auto applied = index.data( Qt::UserRole ).value<ObjectInfoExtractor::ObjectInfo>();
    const auto selectedIndexes = ui->treeView->selectionModel()->selectedIndexes();
    if( !selectedIndexes.isEmpty() && selectedIndexes.first().sibling( selectedIndexes.first().row(), 0 ) == index )
        ui->exportPushButton->setChecked( applied.isExport );

    return applied.uuid == info.uuid && applied.isExport == info.isExport && applied.exportFilePath == info.exportFilePath;
}

void ObjectEditor::onColorLabelDoubleClicked()
{
    updateSelectedObjectInfoParameter( [this]( auto &info )
                                      {
                                          QColorDialog colorDialog;
                                          colorDialog.adjustSize();
                                          if( colorDialog.exec() == QDialog::Accepted )
                                          {
                                              QColor color     = colorDialog.selectedColor();
                                              QPalette palette = ui->colorClickableLabel->palette();
                                              palette.setColor( QPalette::Window, color );
                                              ui->colorClickableLabel->setPalette( palette );
                                              info.tmpPolygonColor.set( color.red(), color.green(), color.blue() );
                                          }
                                      } );
}

void ObjectEditor::onOpacityDoubleSpinBoxValueChanged( double value )
{
    updateSelectedObjectInfoParameter( [value]( auto &info )
                                      {
                                          info.tmpPolygonOpacity = value;
                                      } );
}

// ファイルからオブジェクト情報を取得してモデルに追加し、登録できたかを返す。
bool ObjectEditor::addLocalObjectFile( const QString& filePath, bool fromMcp )
{
    ObjectInfoExtractor extractor( filePath.toUtf8().constData() );
    auto objectInfo = extractor.extractFromLocalFile( fromMcp );
    if( !objectInfo ) return false;

    objectInfo->uuid = QUuid::createUuid().toString( QUuid::WithoutBraces ).toUtf8();
    // MCP は追加後に全行を一度だけ適用する。
    addObjectInfoToModel( *objectInfo, !fromMcp );
    return true;
}

// 可視化モードに応じて全行を適用するローカル処理、またはサーバの登録応答を待つリモート処理を開始する。
ObjectEditor::ObjectLoadResult ObjectEditor::loadObjectFromMCP( const QString& requestId, const QString& filePath )
{
    Q_ASSERT( QThread::currentThread() == thread() );
    using Result = ObjectLoadResult;
    if( !ui->browsePushButton->isEnabled() || !ui->applyPushButton->isEnabled() )
        return Result::Disabled;
    if( *m_viz_mode == Viz::Mode::Local || *m_viz_mode == Viz::Mode::LocalClientAndServer )
        return loadLocalObjectForMCP( filePath );
    if( *m_viz_mode != Viz::Mode::RemoteClientAndServer && *m_viz_mode != Viz::Mode::RemoteInSitu )
        return Result::UnsupportedMode;
    if( !m_web_sockets->isConnected() ) return Result::NotConnected;
    if( !m_mcp_object_load_request_id.isEmpty() ) return Result::Busy;

    const auto uuid = QUuid::createUuid().toString( QUuid::WithoutBraces );
    m_mcp_object_load_request_id = requestId;
    m_mcp_object_load_uuid = uuid;
    if( !sendSelectedFile( filePath, uuid, uuid ) )
    {
        m_mcp_object_load_request_id.clear();
        m_mcp_object_load_uuid.clear();
        return Result::SendFailed;
    }
    m_mcp_object_load_timer.start();
    return Result::Pending;
}

// 指定ファイルの時系列を必要に応じて追加し、モデルで登録を確認してから全行を適用する。
ObjectEditor::ObjectLoadResult ObjectEditor::loadLocalObjectForMCP( const QString& filePath )
{
    using Result = ObjectLoadResult;
    const QFileInfo fileInfo( filePath );
    static const QRegularExpression seriesPattern( QStringLiteral( R"(\A([^_]+)_([0-9]{5})\z)" ) );
    const auto match = seriesPattern.match( fileInfo.completeBaseName() );
    if( !fileInfo.isAbsolute() || fileInfo.suffix().isEmpty() || !match.hasMatch() )
        return Result::InvalidPath;

    const auto directory = fileInfo.absoluteDir().canonicalPath();
    if( directory.isEmpty() ) return Result::LoadFailed;
    const auto name = match.captured( 1 );
    const int timeStep = match.captured( 2 ).toInt();
    const auto extension = QLatin1Char( '.' ) + fileInfo.suffix();
    // モデルの時系列を、ディレクトリ・接頭辞・拡張子と選択した時刻で照合する。
    const auto isRegistered = [&]()
    {
        for( int row = 0; row < m_model->rowCount(); ++row )
        {
            const auto* item = m_model->item( row, 0 );
            if( !item ) continue;
            const auto info = item->data( Qt::UserRole ).value<ObjectInfoExtractor::ObjectInfo>();
            if( info.format == ObjectInfoExtractor::Unknown ||
                info.format == ObjectInfoExtractor::ClientServerPointObject ||
                info.format == ObjectInfoExtractor::InsituServerPointObject ||
                info.format == ObjectInfoExtractor::ServerGlyphObject ) continue;
            if( QString::fromUtf8( info.name ) == name &&
                QString::fromUtf8( info.extension ) == extension &&
                timeStep >= info.timeStep.first && timeStep <= info.timeStep.second &&
                QDir( QString::fromUtf8( info.directory ) ).canonicalPath() == directory )
                return true;
        }
        return false;
    };

    if( !fileInfo.isFile() ) return Result::LoadFailed;
    if( !isRegistered() )
    {
        try
        {
            if( !addLocalObjectFile( fileInfo.absoluteFilePath(), true ) ) return Result::LoadFailed;
        }
        catch( const std::exception& )
        {
            return Result::LoadFailed;
        }
    }

    if( !isRegistered() ) return Result::NotRegistered;
    if( !applyObjectChanges( true ) ) return Result::ApplyFailed;
    return Result::Registered;
}

// サーバへファイル選択を送信し、MCP の場合は照合用 ID も渡す。送信キューに追加できたかを返す。
bool ObjectEditor::sendSelectedFile( const QString& filePath, const QString& uuid, const QString& requestId )
{
    QJsonObject message{
        { QString::fromUtf8( Protocol::Key::Event ), QString::fromUtf8( Protocol::Events::SelectedFile ) },
        { QString::fromUtf8( Protocol::Key::File ), filePath },
        { QString::fromUtf8( Protocol::Key::UUID ), uuid }
    };
    if( !requestId.isEmpty() ) message.insert( QString::fromUtf8( Protocol::Key::RequestId ), requestId );
    return m_web_sockets->text()->sendTextMessage( QJsonDocument( message ).toJson( QJsonDocument::Compact ) ) > 0;
}

// 保留中のリモート読み込みを終了し、元の MCP 要求 ID と結果を通知する。
void ObjectEditor::finishMCPObjectLoad( const QString& code, const QString& message )
{
    if( m_mcp_object_load_request_id.isEmpty() ) return;

    m_mcp_object_load_timer.stop();
    const auto requestId = m_mcp_object_load_request_id;
    m_mcp_object_load_request_id.clear();
    m_mcp_object_load_uuid.clear();
    emit mcpObjectLoadFinished( requestId, code, message );
}

void ObjectEditor::onBrowse()
{
    // NOTE:
    // Local(サーバと接続せずローカルマシンのデータを可視化するモード)
    // LocalClientAndServer(クライアントとサーバを同マシンで起動/接続するモード)
    // -> QFileDialog
    // RemoteClientAndServer(クライアントとサーバを別マシンで起動/接続するモード)
    // RemoteInSitu(クライアントとサーバを別マシンで起動/接続するモード)
    // -> RemoteFileDialog
    switch( *m_viz_mode )
    {
    case Viz::Mode::Local:
    case Viz::Mode::LocalClientAndServer:
    {
        QStringList filePaths = QFileDialog::getOpenFileNames( this, tr("Select 3D data files"), QDir::homePath(),
#ifdef ASSIMP
                                                              tr("Support Files (*.kvsml *.las *.pts *.stl *.fbx *.3ds);;All Files (*.*)")
#else
                                                              tr("Support Files (*.kvsml *.las *.pts *.stl);;All Files (*.*)")
#endif
                                                              );

        if( filePaths.isEmpty() ) return;

        for( const QString& filePath : filePaths )
        {
            if( !addLocalObjectFile( filePath ) )
            {
                emit updateStatusBarMessage( tr( "Failed to load file: %1" ).arg( filePath ) );
            }
        }
        break;
    }
    case Viz::Mode::RemoteClientAndServer:
    case Viz::Mode::RemoteInSitu:
    {
        RemoteFileDialog dlg( m_web_sockets, this );
        if( dlg.exec() == QDialog::Accepted )
        {
            const auto uuid = QUuid::createUuid().toString( QUuid::WithoutBraces );
            sendSelectedFile( dlg.selectedFile(), uuid );
        }
        break;
    }
    default:
        break;
    }
}

void ObjectEditor::onDelete()
{
    const QModelIndexList selectedIndexes = ui->treeView->selectionModel()->selectedIndexes();
    if( selectedIndexes.isEmpty() ) return;

    const int row = selectedIndexes.first().row();
    const auto* item = m_model->item( row, 0 );
    if( !item ) return;
    const auto value = item->data( Qt::UserRole );
    if( !value.canConvert<ObjectInfoExtractor::ObjectInfo>() ) return;
    const auto info = value.value<ObjectInfoExtractor::ObjectInfo>();
    const auto uuid = QString::fromUtf8( info.uuid );
    if( uuid == m_mcp_object_delete_uuid && !m_mcp_object_delete_request_id.isEmpty() ) return;
    if( !removeObjectRow( row, false ) ) return;

    const bool is_remote_mode =
        ( *m_viz_mode == Viz::Mode::LocalClientAndServer  ||
         *m_viz_mode == Viz::Mode::RemoteClientAndServer ||
         *m_viz_mode == Viz::Mode::RemoteInSitu );
    if( is_remote_mode ) sendObjectDelete( uuid );
}

// UUID に対応するモデルの行番号を返す。対象がなければ -1 を返す。
int ObjectEditor::findObjectRow( const QString& uuid ) const
{
    for( int row = 0; row < m_model->rowCount(); ++row )
    {
        const auto* item = m_model->item( row, 0 );
        if( !item ) continue;
        const auto value = item->data( Qt::UserRole );
        if( value.canConvert<ObjectInfoExtractor::ObjectInfo>() &&
            QString::fromUtf8( value.value<ObjectInfoExtractor::ObjectInfo>().uuid ) == uuid ) return row;
    }
    return -1;
}

// 削除対象が唯一のフォーカス対象なら、残る先頭の有効な行を返す。
QStandardItem* ObjectEditor::replacementFocusItem( const int removedRow, const bool applied ) const
{
    const auto removed = m_model->item( removedRow, 0 )->data( Qt::UserRole ).value<ObjectInfoExtractor::ObjectInfo>();
    // NOTE:フォーカス再割当が必要か判定(削除対象がフォーカスで、他にフォーカスが無い場合)
    if( !( applied ? removed.isFocus : removed.tmpIsFocus ) ) return nullptr;

    QStandardItem* first = nullptr;
    for( int row = 0; row < m_model->rowCount(); ++row )
    {
        if( row == removedRow ) continue;
        auto* item = m_model->item( row, 0 );
        if( !item ) continue;
        const auto value = item->data( Qt::UserRole );
        if( !value.canConvert<ObjectInfoExtractor::ObjectInfo>() ) continue;
        const auto info = value.value<ObjectInfoExtractor::ObjectInfo>();
        if( applied ? info.isFocus : info.tmpIsFocus ) return nullptr;
        if( !first ) first = item;
    }
    return first;
}

// モデルとシーンから行を削除する。MCP ではフォーカスと表示座標も確定する。
bool ObjectEditor::removeObjectRow( const int row, const bool applyFocus, const QString& sharedFocusUuid )
{
    auto* item = m_model->item( row, 0 );
    if( !item ) return false;
    const auto value = item->data( Qt::UserRole );
    if( !value.canConvert<ObjectInfoExtractor::ObjectInfo>() ) return false;
    const auto info = value.value<ObjectInfoExtractor::ObjectInfo>();
    const auto uuid = QString::fromUtf8( info.uuid );

    const int sharedFocusRow = sharedFocusUuid.isEmpty() ? -1 : findObjectRow( sharedFocusUuid );
    auto* replacement = sharedFocusRow >= 0 && sharedFocusRow != row
        ? m_model->item( sharedFocusRow, 0 )
        : replacementFocusItem( row, applyFocus );

    // NOTE: フォーカスを他オブジェクトへ移す（必要な場合のみ、先頭の1つに付与）
    if( replacement )
    {
        auto replacementInfo = replacement->data( Qt::UserRole ).value<ObjectInfoExtractor::ObjectInfo>();
        replacementInfo.tmpIsFocus = true;
        if( applyFocus ) replacementInfo.isFocus = true;
        replacement->setData( QVariant::fromValue( replacementInfo ), Qt::UserRole );
    }

    // NOTE:シーンから削除
    if( info.objectID.first != -1 )
    {
        m_screen->scene()->removeObject( info.objectID.first );
        m_registered_time_steps.remove( info.objectID.first );
    }

    // NOTE:Modelから削除
    m_server_polygon_colors_to_confirm.remove( uuid );
    m_server_polygon_opacities_to_confirm.remove( uuid );
    // 受信待ちのデータに削除前の UUID が含まれ得るため、残る行へ適用する前に応答を破棄する。
    if( m_model->rowCount() > 1 && m_is_waiting_server_request && IsServerManagedObject( *m_viz_mode, info.format ) )
        ++m_data_generation;
    if( !m_model->removeRow( row ) ) return false;
    if( m_mcp_object_color_uuid == uuid )
        finishMCPObjectColor( { {}, "object_not_found", "The ObjectEditor object was removed." } );
    if( m_mcp_object_opacity_uuid == uuid )
        finishMCPObjectOpacity( { {}, "object_not_found", "The ObjectEditor object was removed." } );
    if( m_mcp_particle_limit_uuid == uuid )
        finishMCPParticleLimit( { {}, "server_point_object_not_found", "The Server Point Object was removed." } );
    if( m_mcp_object_coordinate_patch.value( QString::fromUtf8( Protocol::Key::UUID ) ) == QJsonValue( uuid ) )
        finishMCPObjectCoordinate( { {}, "server_point_object_not_found", "The Server Point Object was removed." } );

    calculateTotalMinMaxTimeStep();

    // NOTE:全削除時のUI非表示
    if( m_model->rowCount() == 0 )
    {
        setWidgetsVisible( m_group_common_object_widgets,              false );
        setWidgetsVisible( m_group_common_server_point_object_widgets, false );
        setWidgetsVisible( m_group_client_server_point_object_widgets, false );
        setWidgetsVisible( m_group_nontexture_polygon_object_widgets,  false );
    }

    if( applyFocus )
    {
        FocusBounds bounds;
        for( int remaining = 0; remaining < m_model->rowCount(); ++remaining )
        {
            const auto* remainingItem = m_model->item( remaining, 0 );
            if( !remainingItem ) continue;
            const auto data = remainingItem->data( Qt::UserRole );
            if( data.canConvert<ObjectInfoExtractor::ObjectInfo>() )
                bounds.include( data.value<ObjectInfoExtractor::ObjectInfo>() );
        }
        if( bounds.hasFocusedObject )
        {
            m_result_min_object_coords = bounds.min;
            m_result_max_object_coords = bounds.max;
            refreshFocusCoords();
        }
    }

    m_screen->update();
    const auto currentIndex = ui->treeView->currentIndex();
    if( currentIndex.isValid() ) updateUI( currentIndex );
    return true;
}

// 削除要求をサーバへ送る。MCP の要求には照合用 ID と、必要なら共有フォーカスの移行先を含める。
bool ObjectEditor::sendObjectDelete( const QString& uuid, const QString& requestId, const QString& sharedFocusUuid )
{
    if( !m_web_sockets->isConnected() ) return false;

    QJsonObject message{
        { QString::fromUtf8( Protocol::Key::Event ), QString::fromUtf8( Protocol::Events::ObjectDelete ) },
        { QString::fromUtf8( Protocol::Key::UUID ), uuid }
    };
    if( !requestId.isEmpty() ) message.insert( QString::fromUtf8( Protocol::Key::RequestId ), requestId );
    if( !sharedFocusUuid.isEmpty() ) message.insert( QString::fromUtf8( Protocol::Key::FocusUUID ), sharedFocusUuid );
    return m_web_sockets->text()->sendTextMessage( QJsonDocument( message ).toJson( QJsonDocument::Compact ) ) > 0;
}

// 操作権限と対象を確認し、ローカル削除またはサーバ応答待ちを開始する。
ObjectEditor::ObjectUpdateResult ObjectEditor::deleteObjectFromMCP( const QString& requestId, const QString& uuid )
{
    Q_ASSERT( QThread::currentThread() == thread() );
    if( !m_is_operator || !ui->deletePushButton->isEnabled() )
        return { {}, "permission_denied", "ObjectEditor controls are disabled for this client." };
    if( !m_mcp_object_delete_request_id.isEmpty() )
        return { {}, "object_delete_busy", "Another object deletion is waiting for the server." };
    const int row = findObjectRow( uuid );
    if( row < 0 ) return { {}, "object_not_found", "No ObjectEditor object has the specified UUID." };

    const auto info = m_model->item( row, 0 )->data( Qt::UserRole ).value<ObjectInfoExtractor::ObjectInfo>();
    const auto* replacement = replacementFocusItem( row, true );
    QString sharedFocusUuid;
    if( replacement )
    {
        const auto replacementInfo = replacement->data( Qt::UserRole ).value<ObjectInfoExtractor::ObjectInfo>();
        if( IsServerManagedObject( *m_viz_mode, replacementInfo.format ) )
            sharedFocusUuid = QString::fromUtf8( replacementInfo.uuid );
    }

    if( IsServerManagedObject( *m_viz_mode, info.format ) )
    {
        if( !m_web_sockets->isConnected() )
            return { {}, "server_disconnected", "Connect to the server before deleting this object." };
        if( !sendObjectDelete( uuid, requestId, sharedFocusUuid ) )
            return { {}, "object_delete_send_failed", "Could not send the object deletion request." };
        m_mcp_object_delete_request_id = requestId;
        m_mcp_object_delete_uuid = uuid;
        m_mcp_object_delete_timer.start();
        return { {}, {}, {}, true };
    }

    if( !sharedFocusUuid.isEmpty() )
    {
        const auto replacementInfo = replacement->data( Qt::UserRole ).value<ObjectInfoExtractor::ObjectInfo>();
        const QJsonObject patch{
            { QString::fromUtf8( Protocol::Key::UUID ), sharedFocusUuid },
            { QString::fromUtf8( Protocol::Key::IsFocus ), true }
        };
        if( !sendObjectInfoChanges( QJsonArray{ patch }, replacementInfo.minObjectCoord, replacementInfo.maxObjectCoord ) )
            return { {}, "object_delete_send_failed", "Could not send the replacement Focus setting." };
    }

    removeObjectRow( row, true, sharedFocusUuid );
    return confirmMCPObjectDelete( uuid );
}

// 対象 UUID がモデルに残っていないことを確認し、MCP 用の削除結果を返す。
ObjectEditor::ObjectUpdateResult ObjectEditor::confirmMCPObjectDelete( const QString& uuid ) const
{
    if( findObjectRow( uuid ) >= 0 )
        return { {}, "object_delete_failed", "The object is still registered in ObjectEditor." };
    return { { { QString::fromUtf8( Protocol::Key::UUID ), uuid },
               { QString::fromUtf8( Protocol::Key::Deleted ), true } }, {}, {} };
}

// サーバ応答待ちを終了し、元の MCP 要求に削除結果を返す。
void ObjectEditor::finishMCPObjectDelete( const ObjectUpdateResult& response )
{
    if( m_mcp_object_delete_request_id.isEmpty() ) return;
    const auto requestId = m_mcp_object_delete_request_id;
    m_mcp_object_delete_timer.stop();
    m_mcp_object_delete_request_id.clear();
    m_mcp_object_delete_uuid.clear();
    emit mcpObjectDeleteFinished( requestId, response );
}

// 指定 UUID の表示設定だけを適用し、モデルとチェック状態の読み戻し結果を返す。
ObjectEditor::DisplayResult ObjectEditor::setDisplay( const QString& uuid, const bool display )
{
    Q_ASSERT( QThread::currentThread() == thread() );
    if( !m_is_operator || !ui->applyPushButton->isEnabled() ) return DisplayResult::Disabled;

    for( int row = 0; row < m_model->rowCount(); ++row )
    {
        auto* nameItem = m_model->item( row, 0 );
        auto* displayItem = m_model->item( row, 2 );
        if( !nameItem || !displayItem ) continue;

        const auto value = nameItem->data( Qt::UserRole );
        if( !value.canConvert<ObjectInfoExtractor::ObjectInfo>() ) continue;
        auto info = value.value<ObjectInfoExtractor::ObjectInfo>();
        if( QString::fromUtf8( info.uuid ) != uuid ) continue;
        if( !displayItem->isEnabled() ) return DisplayResult::Disabled;

        if( info.isDisplay != display && IsServerManagedObject( *m_viz_mode, info.format ) )
        {
            const QJsonObject patch{
                { QString::fromUtf8( Protocol::Key::UUID ), uuid },
                { QString::fromUtf8( Protocol::Key::IsDisplay ), display }
            };
            if( !sendObjectInfoPatch( patch ) ) return DisplayResult::SendFailed;
        }

        SetObjectDisplay( info, *displayItem, display );
        nameItem->setData( QVariant::fromValue( info ), Qt::UserRole );

        const auto appliedValue = nameItem->data( Qt::UserRole );
        if( !appliedValue.canConvert<ObjectInfoExtractor::ObjectInfo>() ) return DisplayResult::NotApplied;
        const auto applied = appliedValue.value<ObjectInfoExtractor::ObjectInfo>();
        if( applied.isDisplay != display || displayItem->checkState() != ( display ? Qt::Checked : Qt::Unchecked ) )
            return DisplayResult::NotApplied;

        refreshLoadedObjectVisibility( applied );
        return DisplayResult::Applied;
    }
    return DisplayResult::NotFound;
}

// 指定した UUID の Keep Initial を適用し、モデルとチェック状態の確認結果を返す。
ObjectEditor::DisplayResult ObjectEditor::setKeepInitial( const QString& uuid, const bool keepInitial )
{
    Q_ASSERT( QThread::currentThread() == thread() );
    if( !m_is_operator || !ui->applyPushButton->isEnabled() ) return DisplayResult::Disabled;

    for( int row = 0; row < m_model->rowCount(); ++row )
    {
        auto* nameItem = m_model->item( row, 0 );
        auto* keepInitialItem = m_model->item( row, 3 );
        if( !nameItem || !keepInitialItem ) continue;

        const auto value = nameItem->data( Qt::UserRole );
        if( !value.canConvert<ObjectInfoExtractor::ObjectInfo>() ) continue;
        auto info = value.value<ObjectInfoExtractor::ObjectInfo>();
        if( QString::fromUtf8( info.uuid ) != uuid ) continue;
        if( !keepInitialItem->isEnabled() ) return DisplayResult::Disabled;

        if( info.isKeepInitial != keepInitial && IsServerManagedObject( *m_viz_mode, info.format ) )
        {
            const QJsonObject patch{
                { QString::fromUtf8( Protocol::Key::UUID ), uuid },
                { QString::fromUtf8( Protocol::Key::IsKeepInitial ), keepInitial }
            };
            if( !sendObjectInfoPatch( patch ) ) return DisplayResult::SendFailed;
        }

        SetObjectKeepInitial( info, *keepInitialItem, keepInitial );
        nameItem->setData( QVariant::fromValue( info ), Qt::UserRole );

        const auto appliedValue = nameItem->data( Qt::UserRole );
        if( !appliedValue.canConvert<ObjectInfoExtractor::ObjectInfo>() ) return DisplayResult::NotApplied;
        const auto applied = appliedValue.value<ObjectInfoExtractor::ObjectInfo>();
        if( QString::fromUtf8( applied.uuid ) != uuid || applied.isKeepInitial != keepInitial ||
            keepInitialItem->checkState() != ( keepInitial ? Qt::Checked : Qt::Unchecked ) )
            return DisplayResult::NotApplied;

        if( m_scene_time_step >= 0 && m_scene_time_step < applied.timeStep.first )
            refreshLoadedObjectVisibility( applied );
        return DisplayResult::Applied;
    }
    return DisplayResult::NotFound;
}

// 指定した UUID の Keep Final を適用し、モデルとチェック状態の確認結果を返す。
ObjectEditor::DisplayResult ObjectEditor::setKeepFinal( const QString& uuid, const bool keepFinal )
{
    Q_ASSERT( QThread::currentThread() == thread() );
    if( !m_is_operator || !ui->applyPushButton->isEnabled() ) return DisplayResult::Disabled;

    for( int row = 0; row < m_model->rowCount(); ++row )
    {
        auto* nameItem = m_model->item( row, 0 );
        auto* keepFinalItem = m_model->item( row, 4 );
        if( !nameItem || !keepFinalItem ) continue;

        const auto value = nameItem->data( Qt::UserRole );
        if( !value.canConvert<ObjectInfoExtractor::ObjectInfo>() ) continue;
        auto info = value.value<ObjectInfoExtractor::ObjectInfo>();
        if( QString::fromUtf8( info.uuid ) != uuid ) continue;
        if( !keepFinalItem->isEnabled() ) return DisplayResult::Disabled;

        if( info.isKeepFinal != keepFinal && IsServerManagedObject( *m_viz_mode, info.format ) )
        {
            const QJsonObject patch{
                { QString::fromUtf8( Protocol::Key::UUID ), uuid },
                { QString::fromUtf8( Protocol::Key::IsKeepFinal ), keepFinal }
            };
            if( !sendObjectInfoPatch( patch ) ) return DisplayResult::SendFailed;
        }

        SetObjectKeepFinal( info, *keepFinalItem, keepFinal );
        nameItem->setData( QVariant::fromValue( info ), Qt::UserRole );

        const auto appliedValue = nameItem->data( Qt::UserRole );
        if( !appliedValue.canConvert<ObjectInfoExtractor::ObjectInfo>() ) return DisplayResult::NotApplied;
        const auto applied = appliedValue.value<ObjectInfoExtractor::ObjectInfo>();
        if( QString::fromUtf8( applied.uuid ) != uuid || applied.isKeepFinal != keepFinal ||
            keepFinalItem->checkState() != ( keepFinal ? Qt::Checked : Qt::Unchecked ) )
            return DisplayResult::NotApplied;

        if( m_scene_time_step >= 0 && m_scene_time_step > applied.timeStep.second )
            refreshLoadedObjectVisibility( applied );
        return DisplayResult::Applied;
    }
    return DisplayResult::NotFound;
}

// 指定した UUID の Focus だけを適用し、モデルと選択行のチェック状態を確認する。
ObjectEditor::DisplayResult ObjectEditor::setFocus( const QString& uuid, const bool focus )
{
    Q_ASSERT( QThread::currentThread() == thread() );
    if( !m_is_operator || !ui->applyPushButton->isEnabled() || !ui->focusCheckBox->isEnabled() )
        return DisplayResult::Disabled;

    FocusBounds bounds;
    QStandardItem* targetItem = nullptr;
    ObjectInfoExtractor::ObjectInfo targetInfo;
    bool focusChanged = false;
    for( int row = 0; row < m_model->rowCount(); ++row )
    {
        auto* nameItem = m_model->item( row, 0 );
        if( !nameItem ) continue;
        const auto value = nameItem->data( Qt::UserRole );
        if( !value.canConvert<ObjectInfoExtractor::ObjectInfo>() ) continue;

        auto info = value.value<ObjectInfoExtractor::ObjectInfo>();
        if( QString::fromUtf8( info.uuid ) == uuid )
        {
            targetItem = nameItem;
            focusChanged = info.isFocus != focus;
            info.isFocus = info.tmpIsFocus = focus;
            targetInfo = info;
        }
        bounds.include( info );
    }
    if( !targetItem ) return DisplayResult::NotFound;

    const auto minCoords = bounds.hasFocusedObject ? bounds.min : m_result_min_object_coords;
    const auto maxCoords = bounds.hasFocusedObject ? bounds.max : m_result_max_object_coords;
    if( focusChanged && ( IsServerManagedObject( *m_viz_mode, targetInfo.format ) ||
                         ( *m_viz_mode == Viz::Mode::LocalClientAndServer && m_web_sockets->isConnected() ) ) )
    {
        const QJsonObject patch{
            { QString::fromUtf8( Protocol::Key::UUID ), uuid },
            { QString::fromUtf8( Protocol::Key::IsFocus ), focus }
        };
        if( !sendObjectInfoChanges( QJsonArray{ patch }, minCoords, maxCoords ) ) return DisplayResult::SendFailed;
    }

    targetItem->setData( QVariant::fromValue( targetInfo ), Qt::UserRole );
    const auto appliedValue = targetItem->data( Qt::UserRole );
    if( !appliedValue.canConvert<ObjectInfoExtractor::ObjectInfo>() ) return DisplayResult::NotApplied;
    const auto applied = appliedValue.value<ObjectInfoExtractor::ObjectInfo>();
    if( QString::fromUtf8( applied.uuid ) != uuid || applied.isFocus != focus || applied.tmpIsFocus != focus )
        return DisplayResult::NotApplied;

    const auto currentIndex = ui->treeView->currentIndex();
    if( currentIndex.isValid() && currentIndex.row() == targetItem->row() )
    {
        const QSignalBlocker blocker( ui->focusCheckBox );
        ui->focusCheckBox->setChecked( applied.isFocus );
        if( ui->focusCheckBox->isChecked() != focus ) return DisplayResult::NotApplied;
    }

    if( focusChanged )
    {
        m_result_min_object_coords = minCoords;
        m_result_max_object_coords = maxCoords;
        refreshFocusCoords();
    }
    return DisplayResult::Applied;
}

// 権限を確認し、ローカルの色変更またはリモートの色変更要求を開始する。
ObjectEditor::ObjectColorResult ObjectEditor::setObjectColorFromMCP(
    const QString& requestId, const QString& uuid, const kvs::RGBColor& color )
{
    Q_ASSERT( QThread::currentThread() == thread() );
    if( !m_is_operator || !ui->applyPushButton->isEnabled() || !ui->colorClickableLabel->isEnabled() )
        return { {}, "permission_denied", "ObjectEditor controls are disabled for this client." };
    if( !m_mcp_object_color_request_id.isEmpty() )
        return { {}, "object_color_busy", "Another object color update is waiting for the server." };

    const bool remote = *m_viz_mode == Viz::Mode::RemoteClientAndServer || *m_viz_mode == Viz::Mode::RemoteInSitu;
    return updateMCPObjectColor( uuid, color, remote ? requestId : QString{} );
}

// 対象が描画登録済みであれば、サーバへ差分を送るか、シーンに色を適用して読み戻す。
ObjectEditor::ObjectColorResult ObjectEditor::updateMCPObjectColor(
    const QString& uuid, const kvs::RGBColor& color, const QString& remoteRequestId )
{
    const auto uuidKey = QString::fromUtf8( Protocol::Key::UUID );
    const auto colorKey = QString::fromUtf8( Protocol::Key::PolygonColor );
    auto* scene = m_screen->scene();
    for( int row = 0; row < m_model->rowCount(); ++row )
    {
        auto* item = m_model->item( row, 0 );
        if( !item ) continue;
        const auto value = item->data( Qt::UserRole );
        if( !value.canConvert<ObjectInfoExtractor::ObjectInfo>() ) continue;
        auto info = value.value<ObjectInfoExtractor::ObjectInfo>();
        if( QString::fromUtf8( info.uuid ) != uuid ) continue;
        if( !SupportsPolygonAppearance( info.format ) )
            return { {}, "unsupported_object_format", "Object color can only be set for STL and KVSML polygon objects." };

        const auto [objectId, rendererId] = info.objectID;
        auto* polygon = objectId < 0 ? nullptr : dynamic_cast<kvs::PolygonObject*>( scene->object( objectId ) );
        if( !polygon || rendererId < 0 || !scene->renderer( rendererId ) )
            return { {}, "object_not_loaded", "The polygon object is not registered for rendering. Load its time step first." };

        if( !remoteRequestId.isEmpty() )
        {
            const QJsonObject patch{ { uuidKey, uuid }, { colorKey, QJsonArray{ color.r(), color.g(), color.b() } } };
            if( !m_web_sockets->isConnected() )
                return { {}, "server_disconnected", "The server is disconnected." };
            if( !sendObjectInfoPatch( patch, remoteRequestId ) )
                return { {}, "object_apply_failed", "ObjectEditor could not queue the color update for the server." };

            m_mcp_object_color_request_id = remoteRequestId;
            m_mcp_object_color_uuid = uuid;
            m_mcp_object_color = color;
            m_mcp_object_color_superseded = false;
            m_mcp_object_color_timer.start();
            return { {}, {}, {}, true };
        }

        if( !HasPolygonColor( *polygon, color ) )
        {
            polygon->setColor( color );
            replacePolygonRenderer( rendererId );
        }
        const auto* applied = dynamic_cast<const kvs::PolygonObject*>( scene->object( objectId ) );
        if( !applied || !HasPolygonColor( *applied, color ) )
            return { {}, "object_apply_failed", "ObjectEditor could not confirm the color of the rendered polygon." };
        const auto appliedColor = applied->color();

        // 未適用の色編集があれば色見本と一緒に保持する。
        const bool updatePreview = info.tmpPolygonColor == info.polygonColor;
        info.polygonColor = appliedColor;
        if( updatePreview ) info.tmpPolygonColor = appliedColor;
        item->setData( QVariant::fromValue( info ), Qt::UserRole );
        const auto currentIndex = ui->treeView->currentIndex();
        if( updatePreview && currentIndex.isValid() && currentIndex.row() == row )
        {
            auto palette = ui->colorClickableLabel->palette();
            palette.setColor( QPalette::Window, QColor( appliedColor.r(), appliedColor.g(), appliedColor.b() ) );
            ui->colorClickableLabel->setPalette( palette );
        }
        m_screen->update();

        const QVariantList rgb{ int( appliedColor.r() ), int( appliedColor.g() ), int( appliedColor.b() ) };
        return { { { uuidKey, uuid }, { colorKey, rgb } }, {}, {} };
    }
    return { {}, "object_not_found", "No ObjectEditor object matches the specified UUID." };
}

// 対応するサーバ応答の UUID と RGB を照合し、シーンへの反映結果を返す。
void ObjectEditor::onMCPObjectColorResponse( const QJsonObject& payload )
{
    const auto requestId = payload.value( QString::fromUtf8( Protocol::Key::RequestId ) ).toString();
    if( requestId.isEmpty() || requestId != m_mcp_object_color_request_id ) return;

    if( !payload.value( QString::fromUtf8( Protocol::Key::Status ) ).toBool() )
    {
        const auto message = payload.value( QString::fromUtf8( Protocol::Key::Message ) ).toString();
        finishMCPObjectColor( { {}, "remote_object_color_failed", message.isEmpty() ?
            QString( "The server did not confirm the object color update." ) : message } );
        return;
    }

    const auto uuid = payload.value( QString::fromUtf8( Protocol::Key::UUID ) ).toString();
    const auto color = payload.value( QString::fromUtf8( Protocol::Key::PolygonColor ) ).toArray();
    const auto& requested = m_mcp_object_color;
    if( uuid != m_mcp_object_color_uuid || color != QJsonArray{ requested.r(), requested.g(), requested.b() } )
    {
        finishMCPObjectColor( { {}, "object_apply_failed", "The server response did not match the requested UUID and color." } );
        return;
    }
    if( m_mcp_object_color_superseded )
    {
        finishMCPObjectColor( { {}, "object_apply_failed", "A newer ObjectEditor change superseded the requested color." } );
        return;
    }
    const auto response = updateMCPObjectColor( uuid, requested );
    if( response.code.isEmpty() ) m_server_polygon_colors_to_confirm.insert( uuid );
    finishMCPObjectColor( response );
}

// 保留中の色更新を終了し、元の MCP 要求 ID と結果を通知する。
void ObjectEditor::finishMCPObjectColor( const ObjectColorResult& response )
{
    if( m_mcp_object_color_request_id.isEmpty() ) return;
    const auto requestId = m_mcp_object_color_request_id;
    m_mcp_object_color_timer.stop();
    m_mcp_object_color_request_id.clear();
    m_mcp_object_color_uuid.clear();
    emit mcpObjectColorFinished( requestId, response );
}

// 権限を確認し、対象の不透明度をローカルで更新するかサーバへ要求する。
ObjectEditor::ObjectUpdateResult ObjectEditor::setObjectOpacityFromMCP(
    const QString& requestId, const QString& uuid, double opacity )
{
    Q_ASSERT( QThread::currentThread() == thread() );
    if( !m_is_operator || !ui->applyPushButton->isEnabled() || !ui->opacityDoubleSpinBox->isEnabled() )
        return { {}, "permission_denied", "ObjectEditor controls are disabled for this client." };
    if( !m_mcp_object_opacity_request_id.isEmpty() )
        return { {}, "object_opacity_busy", "Another object opacity update is waiting for the server." };

    return updateMCPObjectOpacity( uuid, opacity, requestId );
}

// 対象行だけを更新し、描画用ポリゴンが読み込み済みの場合は不透明度を反映して確認する。
ObjectEditor::ObjectUpdateResult ObjectEditor::updateMCPObjectOpacity(
    const QString& uuid, double opacity, const QString& remoteRequestId )
{
    const auto uuidKey = QString::fromUtf8( Protocol::Key::UUID );
    const auto opacityKey = QString::fromUtf8( Protocol::Key::PolygonOpacity );
    for( int row = 0; row < m_model->rowCount(); ++row )
    {
        auto* item = m_model->item( row, 0 );
        if( !item ) continue;
        const auto value = item->data( Qt::UserRole );
        if( !value.canConvert<ObjectInfoExtractor::ObjectInfo>() ) continue;
        auto info = value.value<ObjectInfoExtractor::ObjectInfo>();
        if( QString::fromUtf8( info.uuid ) != uuid ) continue;
        if( !SupportsPolygonAppearance( info.format ) )
            return { {}, "unsupported_object_format", "Object opacity can only be set for STL and KVSML polygon objects." };

        if( !remoteRequestId.isEmpty() && IsServerManagedObject( *m_viz_mode, info.format ) )
        {
            if( !m_web_sockets->isConnected() )
                return { {}, "server_disconnected", "The server is disconnected." };
            if( !sendObjectInfoPatch( QJsonObject{ { uuidKey, uuid }, { opacityKey, opacity } }, remoteRequestId ) )
                return { {}, "object_apply_failed", "ObjectEditor could not queue the opacity update for the server." };

            m_mcp_object_opacity_request_id = remoteRequestId;
            m_mcp_object_opacity_uuid = uuid;
            m_mcp_object_opacity = opacity;
            m_mcp_object_opacity_superseded = false;
            m_mcp_object_opacity_timer.start();
            return { {}, {}, {}, true };
        }

        const auto setting = static_cast<float>( opacity );
        const auto alpha = static_cast<kvs::UInt8>( setting * 255 );
        const auto [objectId, rendererId] = info.objectID;
        auto* scene = m_screen->scene();
        if( objectId >= 0 )
        {
            auto* polygon = dynamic_cast<kvs::PolygonObject*>( scene->object( objectId ) );
            if( !polygon || rendererId < 0 || !scene->renderer( rendererId ) )
                return { {}, "object_apply_failed", "ObjectEditor could not find the registered polygon and renderer." };
            if( !HasPolygonOpacity( *polygon, alpha ) )
            {
                polygon->setOpacity( alpha );
                replacePolygonRenderer( rendererId );
            }
            if( !HasPolygonOpacity( *polygon, alpha ) )
                return { {}, "object_apply_failed", "ObjectEditor could not confirm the opacity of the rendered polygon." };
        }

        // 適用済みの不透明度だけを更新し、未適用の編集があれば保持する。
        const bool updatePreview = info.tmpPolygonOpacity == info.polygonOpacity;
        info.polygonOpacity = setting;
        if( updatePreview ) info.tmpPolygonOpacity = setting;
        item->setData( QVariant::fromValue( info ), Qt::UserRole );
        const auto applied = item->data( Qt::UserRole ).value<ObjectInfoExtractor::ObjectInfo>();
        if( QString::fromUtf8( applied.uuid ) != uuid || applied.polygonOpacity != setting )
            return { {}, "object_apply_failed", "ObjectEditor could not confirm the applied opacity setting." };

        const double appliedOpacity = std::round( applied.polygonOpacity * 100.0 ) / 100.0;
        const auto currentIndex = ui->treeView->currentIndex();
        if( updatePreview && currentIndex.isValid() && currentIndex.row() == row )
        {
            const QSignalBlocker blocker( ui->opacityDoubleSpinBox );
            ui->opacityDoubleSpinBox->setValue( appliedOpacity );
        }
        m_screen->update();
        return { { { uuidKey, uuid }, { opacityKey, appliedOpacity } }, {}, {} };
    }
    return { {}, "object_not_found", "No ObjectEditor object matches the specified UUID." };
}

// サーバ応答の要求 ID・UUID・不透明度を照合し、対象行への適用結果を返す。
void ObjectEditor::onMCPObjectOpacityResponse( const QJsonObject& payload )
{
    const auto requestId = payload.value( QString::fromUtf8( Protocol::Key::RequestId ) ).toString();
    if( requestId.isEmpty() || requestId != m_mcp_object_opacity_request_id ) return;

    if( !payload.value( QString::fromUtf8( Protocol::Key::Status ) ).toBool() )
    {
        const auto message = payload.value( QString::fromUtf8( Protocol::Key::Message ) ).toString();
        finishMCPObjectOpacity( { {}, "remote_object_opacity_failed", message.isEmpty() ?
            QString( "The server did not confirm the object opacity update." ) : message } );
        return;
    }

    const auto uuid = payload.value( QString::fromUtf8( Protocol::Key::UUID ) ).toString();
    const double opacity = payload.value( QString::fromUtf8( Protocol::Key::PolygonOpacity ) ).toDouble( -1.0 );
    if( uuid != m_mcp_object_opacity_uuid || opacity != m_mcp_object_opacity )
    {
        finishMCPObjectOpacity( { {}, "object_apply_failed", "The server response did not match the requested UUID and opacity." } );
        return;
    }
    if( m_mcp_object_opacity_superseded )
    {
        finishMCPObjectOpacity( { {}, "object_apply_failed", "A newer ObjectEditor change superseded the requested opacity." } );
        return;
    }

    const auto response = updateMCPObjectOpacity( uuid, opacity );
    if( response.code.isEmpty() ) m_server_polygon_opacities_to_confirm.insert( uuid );
    finishMCPObjectOpacity( response );
}

// 保留中の不透明度更新を終了し、元の MCP 要求 ID と結果を通知する。
void ObjectEditor::finishMCPObjectOpacity( const ObjectUpdateResult& response )
{
    if( m_mcp_object_opacity_request_id.isEmpty() ) return;
    const auto requestId = m_mcp_object_opacity_request_id;
    m_mcp_object_opacity_timer.stop();
    m_mcp_object_opacity_request_id.clear();
    m_mcp_object_opacity_uuid.clear();
    emit mcpObjectOpacityFinished( requestId, response );
}

// Object Editor に登録されている CS と IS のサーバポイントオブジェクトの行を返す。
QList<QStandardItem*> ObjectEditor::serverPointObjects() const
{
    QList<QStandardItem*> objects;
    for( int row = 0; row < m_model->rowCount(); ++row )
    {
        auto* item = m_model->item( row, 0 );
        if( !item ) continue;
        const auto value = item->data( Qt::UserRole );
        if( value.canConvert<ObjectInfoExtractor::ObjectInfo>() &&
            ObjectInfoExtractor::isServerPointObject( value.value<ObjectInfoExtractor::ObjectInfo>().format ) )
            objects.append( item );
    }
    return objects;
}

// 値と操作権限を確認し、唯一のサーバポイントオブジェクトに対する更新要求を送る。
ObjectEditor::ObjectUpdateResult ObjectEditor::setParticleLimitFromMCP( const QString& requestId, int particleLimit )
{
    Q_ASSERT( QThread::currentThread() == thread() );
    const int minimum = ui->particleLimitSpinBox->minimum();
    const int maximum = ui->particleLimitSpinBox->maximum();
    if( particleLimit < minimum || particleLimit > maximum )
        return { {}, "invalid_arguments", QString( "Specify a particle limit from %1 to %2." ).arg( minimum ).arg( maximum ) };

    const auto objects = serverPointObjects();
    if( objects.isEmpty() )
        return { {}, "server_point_object_not_found", "Object Editor has no Server Point Object." };
    if( objects.size() != 1 )
        return { {}, "multiple_server_point_objects", "Object Editor has multiple Server Point Objects." };
    if( !m_is_operator || !ui->applyPushButton->isEnabled() || !ui->particleLimitSpinBox->isEnabled() )
        return { {}, "permission_denied", "ObjectEditor controls are disabled for this client." };
    if( !m_web_sockets->isConnected() )
        return { {}, "server_disconnected", "The server is disconnected." };
    if( !m_mcp_particle_limit_request_id.isEmpty() )
        return { {}, "particle_limit_busy", "Another particle limit update is waiting for the server." };

    const auto info = objects.first()->data( Qt::UserRole ).value<ObjectInfoExtractor::ObjectInfo>();
    const auto uuid = QString::fromUtf8( info.uuid );
    const QJsonObject patch{
        { QString::fromUtf8( Protocol::Key::UUID ), uuid },
        { QString::fromUtf8( Protocol::Key::ParticleLimit ), particleLimit }
    };
    if( !sendObjectInfoPatch( patch, requestId ) )
        return { {}, "object_apply_failed", "ObjectEditor could not queue the particle limit update for the server." };

    m_mcp_particle_limit_request_id = requestId;
    m_mcp_particle_limit_uuid = uuid;
    m_mcp_particle_limit = particleLimit;
    m_mcp_particle_limit_initial_draft = info.tmpParticleLimit;
    m_mcp_particle_limit_superseded = false;
    m_mcp_particle_limit_timer.start();
    return { {}, {}, {}, true };
}

// 対応する成功応答の UUID と値を照合し、対象行の適用済み設定を読み直して返す。
void ObjectEditor::onMCPParticleLimitResponse( const QJsonObject& payload )
{
    const auto requestId = payload.value( QString::fromUtf8( Protocol::Key::RequestId ) ).toString();
    if( requestId.isEmpty() || requestId != m_mcp_particle_limit_request_id ) return;

    if( !payload.value( QString::fromUtf8( Protocol::Key::Status ) ).toBool() )
    {
        const auto message = payload.value( QString::fromUtf8( Protocol::Key::Message ) ).toString();
        finishMCPParticleLimit( { {}, "remote_particle_limit_failed", message.isEmpty() ?
            QString( "The server did not confirm the particle limit update." ) : message } );
        return;
    }

    const auto uuid = payload.value( QString::fromUtf8( Protocol::Key::UUID ) ).toString();
    const auto limitKey = QString::fromUtf8( Protocol::Key::ParticleLimit );
    const int particleLimit = payload.value( limitKey ).toInt( -1 );
    if( uuid != m_mcp_particle_limit_uuid || particleLimit != m_mcp_particle_limit )
    {
        finishMCPParticleLimit( { {}, "object_apply_failed", "The server response did not match the requested UUID and particle limit." } );
        return;
    }
    if( m_mcp_particle_limit_superseded )
    {
        finishMCPParticleLimit( { {}, "object_apply_failed", "A newer ObjectEditor change superseded the requested particle limit." } );
        return;
    }

    for( auto* item : serverPointObjects() )
    {
        auto info = item->data( Qt::UserRole ).value<ObjectInfoExtractor::ObjectInfo>();
        if( QString::fromUtf8( info.uuid ) != uuid ) continue;

        // 応答待ちの間に入力された未適用の値は保持する。
        if( info.tmpParticleLimit == m_mcp_particle_limit_initial_draft || info.tmpParticleLimit == info.particleLimit )
            info.tmpParticleLimit = particleLimit;
        info.particleLimit = particleLimit;
        item->setData( QVariant::fromValue( info ), Qt::UserRole );

        const auto applied = item->data( Qt::UserRole ).value<ObjectInfoExtractor::ObjectInfo>();
        if( QString::fromUtf8( applied.uuid ) != uuid || applied.particleLimit != particleLimit )
        {
            finishMCPParticleLimit( { {}, "object_apply_failed", "ObjectEditor could not confirm the applied particle limit." } );
            return;
        }
        if( ui->treeView->currentIndex().row() == item->row() )
        {
            const QSignalBlocker blocker( ui->particleLimitSpinBox );
            ui->particleLimitSpinBox->setValue( applied.tmpParticleLimit );
        }
        finishMCPParticleLimit( { { { limitKey, applied.particleLimit } }, {}, {} } );
        return;
    }

    finishMCPParticleLimit( { {}, "server_point_object_not_found", "The Server Point Object is no longer registered in Object Editor." } );
}

// 保留中の Particle Limit 更新を終了し、元の MCP 要求 ID と結果を通知する。
void ObjectEditor::finishMCPParticleLimit( const ObjectUpdateResult& response )
{
    if( m_mcp_particle_limit_request_id.isEmpty() ) return;
    const auto requestId = m_mcp_particle_limit_request_id;
    m_mcp_particle_limit_timer.stop();
    m_mcp_particle_limit_request_id.clear();
    m_mcp_particle_limit_uuid.clear();
    emit mcpParticleLimitFinished( requestId, response );
}

// CS モードで唯一のサーバポイントオブジェクトの Export を切り替え、確認した状態を返す。
ObjectEditor::ObjectUpdateResult ObjectEditor::setObjectExportFromMCP( bool enabled, const QString& outputDirectory )
{
    Q_ASSERT( QThread::currentThread() == thread() );
    if( *m_viz_mode != Viz::Mode::LocalClientAndServer && *m_viz_mode != Viz::Mode::RemoteClientAndServer )
        return { {}, "unsupported_visualization_mode", "Object export can only be set in CS mode." };

    const auto objects = serverPointObjects();
    if( objects.isEmpty() )
        return { {}, "server_point_object_not_found", "Object Editor has no Server Point Object." };
    if( objects.size() != 1 )
        return { {}, "multiple_server_point_objects", "Object Editor has multiple Server Point Objects." };
    const auto index = objects.first()->index();
    const auto info = index.data( Qt::UserRole ).value<ObjectInfoExtractor::ObjectInfo>();
    if( info.format != ObjectInfoExtractor::ClientServerPointObject )
        return { {}, "unsupported_visualization_mode", "Object export can only be set for a CS Server Point Object." };

    QString directory;
    if( enabled )
    {
        const QFileInfo directoryInfo( outputDirectory );
        if( outputDirectory.isEmpty() || !directoryInfo.isDir() )
            return { {}, "invalid_export_directory", "The export directory must be an existing directory on the PBVR client." };
        directory = directoryInfo.absoluteFilePath();
    }

    if( !applyObjectExport( index, directory ) )
        return { {}, "object_apply_failed", "Object Editor could not confirm the requested export setting." };

    return { { { QString::fromUtf8( Protocol::Key::IsExport ), enabled } }, {}, {} };
}

// 唯一のサーバポイントオブジェクトが CS 型の場合に、3軸の座標式の更新を要求する。
ObjectEditor::ObjectUpdateResult ObjectEditor::setObjectCoordinateFromMCP( const QString& requestId, const QJsonObject& coordinates )
{
    Q_ASSERT( QThread::currentThread() == thread() );
    if( *m_viz_mode != Viz::Mode::LocalClientAndServer && *m_viz_mode != Viz::Mode::RemoteClientAndServer )
        return { {}, "unsupported_visualization_mode", "Object coordinates can only be set in CS mode." };

    const auto objects = serverPointObjects();
    if( objects.isEmpty() )
        return { {}, "server_point_object_not_found", "Object Editor has no Server Point Object." };
    if( objects.size() != 1 )
        return { {}, "multiple_server_point_objects", "Object Editor has multiple Server Point Objects." };
    const auto info = objects.first()->data( Qt::UserRole ).value<ObjectInfoExtractor::ObjectInfo>();
    if( info.format != ObjectInfoExtractor::ClientServerPointObject )
        return { {}, "unsupported_visualization_mode", "Object coordinates can only be set for a CS Server Point Object." };

    if( !m_web_sockets->isConnected() )
        return { {}, "server_disconnected", "The server is disconnected." };
    if( !m_is_operator || !ui->applyPushButton->isEnabled() )
        return { {}, "permission_denied", "ObjectEditor controls are disabled for this client." };
    if( !m_mcp_object_coordinate_request_id.isEmpty() )
        return { {}, "object_coordinate_busy", "Another object coordinate update is waiting for the server." };

    auto patch = coordinates;
    patch[QString::fromUtf8( Protocol::Key::UUID )] = QString::fromStdString( info.uuid );
    if( !sendObjectInfoPatch( patch, requestId ) )
        return { {}, "object_apply_failed", "ObjectEditor could not queue the coordinate update for the server." };

    m_mcp_object_coordinate_initial_draft = {
        { QString::fromUtf8( Protocol::Key::CoordinateX ), QString::fromStdString( info.tmpCoordinateX ) },
        { QString::fromUtf8( Protocol::Key::CoordinateY ), QString::fromStdString( info.tmpCoordinateY ) },
        { QString::fromUtf8( Protocol::Key::CoordinateZ ), QString::fromStdString( info.tmpCoordinateZ ) }
    };
    m_mcp_object_coordinate_request_id = requestId;
    m_mcp_object_coordinate_patch = patch;
    m_mcp_object_coordinate_timer.start();
    return { {}, {}, {}, true };
}

// 応答の UUID と3軸の値を照合し、モデルに反映した確定値を返す。
void ObjectEditor::onMCPObjectCoordinateResponse( const QJsonObject& payload )
{
    const auto requestId = payload.value( QString::fromUtf8( Protocol::Key::RequestId ) ).toString();
    if( requestId.isEmpty() || requestId != m_mcp_object_coordinate_request_id ) return;

    if( !payload.value( QString::fromUtf8( Protocol::Key::Status ) ).toBool() )
    {
        const auto message = payload.value( QString::fromUtf8( Protocol::Key::Message ) ).toString();
        finishMCPObjectCoordinate( { {}, "remote_object_coordinate_failed", message.isEmpty() ?
            QString( "The server did not confirm the coordinate update." ) : message } );
        return;
    }

    for( auto it = m_mcp_object_coordinate_patch.constBegin(); it != m_mcp_object_coordinate_patch.constEnd(); ++it )
    {
        if( payload.value( it.key() ) == it.value() ) continue;
        finishMCPObjectCoordinate( { {}, "object_apply_failed", "The server response did not match the requested object UUID and coordinates." } );
        return;
    }

    const auto uuidKey = QString::fromUtf8( Protocol::Key::UUID );
    const auto uuid = payload.value( uuidKey ).toString();
    const auto objects = serverPointObjects();
    const auto target = std::find_if( objects.cbegin(), objects.cend(), [&]( const QStandardItem* item )
    {
        const auto info = item->data( Qt::UserRole ).value<ObjectInfoExtractor::ObjectInfo>();
        return info.format == ObjectInfoExtractor::ClientServerPointObject && QString::fromStdString( info.uuid ) == uuid;
    } );
    if( target == objects.cend() )
    {
        finishMCPObjectCoordinate( { {}, "server_point_object_not_found", "The CS Server Point Object is no longer registered." } );
        return;
    }

    auto* item = *target;
    const auto xKey = QString::fromUtf8( Protocol::Key::CoordinateX );
    const auto yKey = QString::fromUtf8( Protocol::Key::CoordinateY );
    const auto zKey = QString::fromUtf8( Protocol::Key::CoordinateZ );
    auto info = item->data( Qt::UserRole ).value<ObjectInfoExtractor::ObjectInfo>();
    const auto applyCoordinate = [&]( const QString& key, std::string& applied, std::string& draft )
    {
        if( m_mcp_object_coordinate_gui_changes.contains( key ) ) return;
        const auto confirmed = payload.value( key ).toString().toStdString();
        // 応答を待つ間に入力された式は未適用の編集として保持する。
        if( draft == applied || QString::fromStdString( draft ) == m_mcp_object_coordinate_initial_draft.value( key ).toString() )
            draft = confirmed;
        applied = confirmed;
    };
    applyCoordinate( xKey, info.coordinateX, info.tmpCoordinateX );
    applyCoordinate( yKey, info.coordinateY, info.tmpCoordinateY );
    applyCoordinate( zKey, info.coordinateZ, info.tmpCoordinateZ );
    item->setData( QVariant::fromValue( info ), Qt::UserRole );
    if( ui->treeView->currentIndex().row() == item->row() )
    {
        const QSignalBlocker xBlocker( ui->coordinateXLineEdit );
        const QSignalBlocker yBlocker( ui->coordinateYLineEdit );
        const QSignalBlocker zBlocker( ui->coordinateZLineEdit );
        ui->coordinateXLineEdit->setText( QString::fromStdString( info.tmpCoordinateX ) );
        ui->coordinateYLineEdit->setText( QString::fromStdString( info.tmpCoordinateY ) );
        ui->coordinateZLineEdit->setText( QString::fromStdString( info.tmpCoordinateZ ) );
    }

    const auto applied = item->data( Qt::UserRole ).value<ObjectInfoExtractor::ObjectInfo>();
    if( applied.coordinateX != payload.value( xKey ).toString().toStdString() ||
        applied.coordinateY != payload.value( yKey ).toString().toStdString() ||
        applied.coordinateZ != payload.value( zKey ).toString().toStdString() )
    {
        finishMCPObjectCoordinate( { {}, "object_apply_failed", "ObjectEditor could not confirm the requested coordinates after a concurrent change." } );
        return;
    }
    finishMCPObjectCoordinate( { {
        { uuidKey, QString::fromStdString( applied.uuid ) },
        { xKey, QString::fromStdString( applied.coordinateX ) },
        { yKey, QString::fromStdString( applied.coordinateY ) },
        { zKey, QString::fromStdString( applied.coordinateZ ) }
    }, {}, {} } );
}

// 保留中の座標更新を終了し、元の MCP 要求 ID と結果を通知する。
void ObjectEditor::finishMCPObjectCoordinate( const ObjectUpdateResult& response )
{
    if( m_mcp_object_coordinate_request_id.isEmpty() ) return;
    const auto requestId = m_mcp_object_coordinate_request_id;
    m_mcp_object_coordinate_timer.stop();
    m_mcp_object_coordinate_request_id.clear();
    m_mcp_object_coordinate_patch = {};
    m_mcp_object_coordinate_initial_draft = {};
    m_mcp_object_coordinate_gui_changes.clear();
    emit mcpObjectCoordinateFinished( requestId, response );
}

// 設定差分とフォーカス範囲を既存の ObjectInfoParameter メッセージで送信キューに追加する。
bool ObjectEditor::sendObjectInfoChanges( const QJsonArray& patches, const kvs::Vec3& minCoords, const kvs::Vec3& maxCoords )
{
    QJsonObject message{
        { QString::fromUtf8( Protocol::Key::Event ), QString::fromUtf8( Protocol::Events::ObjectInfoParameter ) },
        { QString::fromUtf8( Protocol::Key::ResultMinObjectCoords ), QJsonArray{ minCoords.x(), minCoords.y(), minCoords.z() } },
        { QString::fromUtf8( Protocol::Key::ResultMaxObjectCoords ), QJsonArray{ maxCoords.x(), maxCoords.y(), maxCoords.z() } }
    };
    if( !patches.isEmpty() ) message[QString::fromUtf8( Protocol::Key::Objects )] = patches;

    return m_web_sockets->isConnected() &&
           m_web_sockets->text()->sendTextMessage( QJsonDocument( message ).toJson( QJsonDocument::Compact ) ) > 0;
}

// 対象行の設定差分を既存の ObjectInfoParameter メッセージで送信キューに追加する。
bool ObjectEditor::sendObjectInfoPatch( const QJsonObject& patch, const QString& requestId )
{
    QJsonObject message{
        { QString::fromUtf8( Protocol::Key::Event ), QString::fromUtf8( Protocol::Events::ObjectInfoParameter ) },
        { QString::fromUtf8( Protocol::Key::Objects ), QJsonArray{ patch } }
    };
    if( !requestId.isEmpty() ) message.insert( QString::fromUtf8( Protocol::Key::RequestId ), requestId );
    return m_web_sockets->isConnected() &&
           m_web_sockets->text()->sendTextMessage( QJsonDocument( message ).toJson( QJsonDocument::Compact ) ) > 0;
}

// 現在のシーン時刻に対応するデータが読み込み済みなら、適用済み設定に従って表示する。
void ObjectEditor::refreshLoadedObjectVisibility( const ObjectInfoExtractor::ObjectInfo& info )
{
    auto* object = info.objectID.first < 0 ? nullptr : m_screen->scene()->object( info.objectID.first );
    if( !object ) return;

    const int step = m_scene_time_step < 0 ? -1 : ObjectDisplayTimeStep( info, m_scene_time_step );
    if( info.isDisplay && step >= 0 && step == m_registered_time_steps.value( info.objectID.first, -1 ) )
        object->show();
    else
        object->hide();
    m_screen->update();
}

void ObjectEditor::onApply()
{
    applyObjectChanges();
}

// モデル内の編集を一括適用する。requireServerQueue が true の場合は、送信失敗時に編集内容を未適用のまま保持する。
bool ObjectEditor::applyObjectChanges( bool requireServerQueue )
{
    // NOTE:フォーカス対象の最小最大オブジェクト座標の計算結果格納用変数
    FocusBounds bounds;

    // NOTE:差分送信用パッチ
    QJsonArray patchArray;
    QList<QPair<QStandardItem*, QVariant>> updatedRows;
    QSet<QString> changedPolygonColors;
    bool supersedesMCPColor = false;
    QSet<QString> changedPolygonOpacities;
    bool supersedesMCPOpacity = false;
    std::optional<int> appliedPendingParticleLimit;
    QSet<QString> changedPendingCoordinates;

    for( int row = 0; row < m_model->rowCount(); ++row )
    {
        QStandardItem* nameItem        = m_model->item( row, 0 );
        QStandardItem* displayItem     = m_model->item( row, 2 );
        QStandardItem* keepInitialItem = m_model->item( row, 3 );
        QStandardItem* keepFinalItem   = m_model->item( row, 4 );
        if( !nameItem || !displayItem || !keepInitialItem || !keepFinalItem ) continue;

        QVariant var = nameItem->data( Qt::UserRole );
        if( !var.canConvert<ObjectInfoExtractor::ObjectInfo>() ) continue;

        ObjectInfoExtractor::ObjectInfo objectInfo = var.value<ObjectInfoExtractor::ObjectInfo>();

        // NOTE:display, keepInitial, keepFinalのチェックボックス状態をtmpに格納
        // FIXME:dispaly, keepInitial, keepFinalのtmpIsは不要かもしれません
        objectInfo.tmpIsDisplay     = ( displayItem->checkState()     == Qt::Checked );
        objectInfo.tmpIsKeepInitial = ( keepInitialItem->checkState() == Qt::Checked );
        objectInfo.tmpIsKeepFinal   = ( keepFinalItem->checkState()   == Qt::Checked );

        // NOTE:オブジェクト用パッチ
        QJsonObject patch;
        patch[QString::fromUtf8( Protocol::Key::UUID )] = QString::fromUtf8( objectInfo.uuid );

        // NOTE:以下isHogeの確定
        // 全オブジェクト共通
        if( objectInfo.isDisplay != objectInfo.tmpIsDisplay )
        {
            objectInfo.isDisplay = objectInfo.tmpIsDisplay;
            patch[QString::fromUtf8( Protocol::Key::IsDisplay )] = objectInfo.isDisplay;
        }
        if( objectInfo.isKeepInitial != objectInfo.tmpIsKeepInitial )
        {
            SetObjectKeepInitial( objectInfo, *keepInitialItem, objectInfo.tmpIsKeepInitial );
            patch[QString::fromUtf8(Protocol::Key::IsKeepInitial)] = objectInfo.isKeepInitial;
        }
        if( objectInfo.isKeepFinal != objectInfo.tmpIsKeepFinal )
        {
            SetObjectKeepFinal( objectInfo, *keepFinalItem, objectInfo.tmpIsKeepFinal );
            patch[QString::fromUtf8( Protocol::Key::IsKeepFinal )] = objectInfo.isKeepFinal;
        }
        if( objectInfo.isFocus != objectInfo.tmpIsFocus )
        {
            objectInfo.isFocus = objectInfo.tmpIsFocus;
            patch[QString::fromUtf8( Protocol::Key::IsFocus )] = objectInfo.isFocus;
        }

        // サーバポイントオブジェクト(ClientServer/In-Situ共通)
        if( objectInfo.particleLimit != objectInfo.tmpParticleLimit )
        {
            objectInfo.particleLimit = objectInfo.tmpParticleLimit;
            patch[QString::fromUtf8( Protocol::Key::ParticleLimit )] = objectInfo.particleLimit;
            if( QString::fromUtf8( objectInfo.uuid ) == m_mcp_particle_limit_uuid )
                appliedPendingParticleLimit = objectInfo.particleLimit;
        }
        // NOTE:(extraOpacityFactor)は一時的に無効にしています。必要になったら下記のコードの削除とextraOpacityFactorに関係するコードのコメント文を元に戻せば使えるはずです。
        // if( objectInfo.extraOpacityFactor != objectInfo.tmpExtraOpacityFactor )
        // {
        //     objectInfo.extraOpacityFactor = objectInfo.tmpExtraOpacityFactor;
        //     patch[QString::fromUtf8( Protocol::Key::ExtraOpacityFactor )] = objectInfo.extraOpacityFactor;
        // }

        // サーバポイントオブジェクト(ClientServerのみ)
        auto updateCoord = [&](const QString& key, std::string& dst, const std::string& src)
        {
            if( dst != src )
            {
                dst = src;
                patch[key] = QString::fromUtf8( dst );
                if( m_mcp_object_coordinate_patch.value( QString::fromUtf8( Protocol::Key::UUID ) ) ==
                    QJsonValue( QString::fromStdString( objectInfo.uuid ) ) )
                    changedPendingCoordinates.insert( key );
            }
        };
        updateCoord( QString::fromUtf8( Protocol::Key::CoordinateX ), objectInfo.coordinateX, objectInfo.tmpCoordinateX );
        updateCoord( QString::fromUtf8( Protocol::Key::CoordinateY ), objectInfo.coordinateY, objectInfo.tmpCoordinateY );
        updateCoord( QString::fromUtf8( Protocol::Key::CoordinateZ ), objectInfo.coordinateZ, objectInfo.tmpCoordinateZ );

        // テスクチャ無しポリゴン(.stlのみ) // FIXME:KVSMLPolygonObjectは不透明度のみ操作できるようにしたほうがいいかもしれません。
        if( objectInfo.polygonColor.r() != objectInfo.tmpPolygonColor.r() ||
            objectInfo.polygonColor.g() != objectInfo.tmpPolygonColor.g() ||
            objectInfo.polygonColor.b() != objectInfo.tmpPolygonColor.b() )
        {
            objectInfo.polygonColor = objectInfo.tmpPolygonColor;
            objectInfo.needSameTimeStepReplace = true;
            const auto uuid = QString::fromUtf8( objectInfo.uuid );
            changedPolygonColors.insert( uuid );
            if( uuid == m_mcp_object_color_uuid )
                supersedesMCPColor = !( objectInfo.polygonColor == m_mcp_object_color );

            QJsonArray color;
            color.append( objectInfo.polygonColor.r() );
            color.append( objectInfo.polygonColor.g() );
            color.append( objectInfo.polygonColor.b() );
            patch[QString::fromUtf8( Protocol::Key::PolygonColor )] = color;
        }
        if( objectInfo.polygonOpacity != objectInfo.tmpPolygonOpacity )
        {
            objectInfo.polygonOpacity = objectInfo.tmpPolygonOpacity;
            objectInfo.needSameTimeStepReplace = true;
            const auto uuid = QString::fromUtf8( objectInfo.uuid );
            changedPolygonOpacities.insert( uuid );
            if( uuid == m_mcp_object_opacity_uuid )
                supersedesMCPOpacity = objectInfo.polygonOpacity != static_cast<float>( m_mcp_object_opacity );
            patch[QString::fromUtf8( Protocol::Key::PolygonOpacity )] = objectInfo.polygonOpacity;
        }

        // NOTE:フォーカス対象のオブジェクトのみ、全体のmin/max座標計算に含める
        bounds.include( objectInfo );

        // NOTE:モデルへ反映
        if( requireServerQueue ) updatedRows.emplaceBack( nameItem, QVariant::fromValue( objectInfo ) );
        else nameItem->setData( QVariant::fromValue( objectInfo ), Qt::UserRole );

        // NOTE:uuid以外が入っていれば送信対象
        if( patch.keys().size() > 1 )
        {
            patchArray.append( patch );
        }
    }

    const auto resultMinObjectCoords = bounds.hasFocusedObject ? bounds.min : m_result_min_object_coords;
    const auto resultMaxObjectCoords = bounds.hasFocusedObject ? bounds.max : m_result_max_object_coords;

    // MCP では送信できた場合にのみ、未適用の編集を確定する。
    const auto sendChanges = [&]()
    {
        if( ( *m_viz_mode != Viz::Mode::LocalClientAndServer &&
              *m_viz_mode != Viz::Mode::RemoteClientAndServer &&
              *m_viz_mode != Viz::Mode::RemoteInSitu ) || !m_web_sockets->isConnected() )
            return true;

        return sendObjectInfoChanges( patchArray, resultMinObjectCoords, resultMaxObjectCoords );
    };
    if( requireServerQueue && !sendChanges() ) return false;
    for( const auto& [item, value] : updatedRows ) item->setData( value, Qt::UserRole );
    m_server_polygon_colors_to_confirm.subtract( changedPolygonColors );
    if( changedPolygonColors.contains( m_mcp_object_color_uuid ) ) m_mcp_object_color_superseded = supersedesMCPColor;
    m_server_polygon_opacities_to_confirm.subtract( changedPolygonOpacities );
    if( changedPolygonOpacities.contains( m_mcp_object_opacity_uuid ) ) m_mcp_object_opacity_superseded = supersedesMCPOpacity;

    // NOTE:resultObjectCoordsの反映
    m_result_min_object_coords = resultMinObjectCoords;
    m_result_max_object_coords = resultMaxObjectCoords;

    refreshFocusCoords();

    const bool sent = requireServerQueue || sendChanges();
    if( sent ) m_mcp_object_coordinate_gui_changes.unite( changedPendingCoordinates );
    else if( !changedPendingCoordinates.isEmpty() )
        finishMCPObjectCoordinate( { {}, "object_apply_failed", "A concurrent ObjectEditor coordinate change could not be sent to the server." } );
    if( appliedPendingParticleLimit )
    {
        m_mcp_particle_limit_superseded = *appliedPendingParticleLimit != m_mcp_particle_limit;
        if( !sent )
            finishMCPParticleLimit( { {}, "object_apply_failed", "A concurrent ObjectEditor change could not be sent to the server." } );
    }
    return sent;
}
