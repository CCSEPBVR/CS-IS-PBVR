#include "Communication.h"
#include "../../Shared/GlyphRefreshWire.h"
#include <QtEndian>
#include "ui_Communication.h"
#include "../MCP/MCPState.h"

#ifdef Q_OS_LINUX
#include <QColor>
#include <QPalette>
#endif
#include <QDebug>
#include <QHostAddress>
#include <QScrollBar>
#include <QTextCursor>
#include <QUrlQuery>
#include <algorithm>
#include <cmath>
#include <limits>
#include <kvs/IDManager>

namespace
{
// 共有一覧の行を User ID と Translation、Scale、Rotation に変換する。
QVariantMap shareListEntry( int userID, const kvs::Xform& xform )
{
    const auto matrix = xform.scaledRotation();
    QVariantList scale;
    QVariantList rotation;
    double scales[3];
    for( int col = 0; col < 3; ++col )
    {
        scales[col] = std::hypot( static_cast<double>( matrix[0][col] ), matrix[1][col], matrix[2][col] );
        scale.append( scales[col] );
    }
    for( int row = 0; row < 3; ++row )
    {
        QVariantList values;
        for( int col = 0; col < 3; ++col )
        {
            // 長さがゼロの列は元の回転を特定できないため、単位行列の列を使う。
            values.append( scales[col] > 0.0 ? matrix[row][col] / scales[col] : static_cast<double>( row == col ) );
        }
        rotation.append( QVariant( values ) );
    }
    return {
        { QString::fromUtf8( Protocol::Key::UserID ), userID },
        { QString::fromUtf8( Protocol::Key::McpView ), QVariantMap{
            { QString::fromUtf8( Protocol::Key::McpTranslation ), MCPState::vector( xform.translation() ) },
            { QString::fromUtf8( Protocol::Key::McpScale ), scale },
            { QString::fromUtf8( Protocol::Key::McpRotation ), rotation }
        } }
    };
}
}

Communication::Communication( kvs::qt::jaea::Screen* screen, WebSocketPair* webSockets, Viz::Mode* vizMode, QWidget* parent )
    : QDockWidget( parent )
    , ui( new Ui::Communication )
    , m_screen( screen )
    , m_web_sockets( webSockets )
    , m_viz_mode( vizMode )
{
    ui->setupUi( this );

#ifdef Q_OS_LINUX
    const auto setPlaceholderTextColor = []( QLineEdit* line_edit )
    {
        QPalette palette = line_edit->palette();
        palette.setColor( QPalette::PlaceholderText, QColor( 128, 128, 128, 255 ) );
        line_edit->setPalette( palette );
    };

    setPlaceholderTextColor( ui->volumeDataFilePathLineEdit );
    setPlaceholderTextColor( ui->transferFunctionFilePathLineEdit );
    setPlaceholderTextColor( ui->transferOperatorIDlineEdit );
    setPlaceholderTextColor( ui->chatLineEdit );
#endif

    ui->uniformRadioButton->setChecked( true );    // NOTE:起動時デフォルトはUniformサンプリング
    ui->disconnectPushButton->setEnabled( false ); // NOTE:起動時デフォルトは未接続のため無効
    ui->addressLineEdit->setText( "ws://127.0.0.1:60000" );

    connect( ui->connectPushButton                 ,&QPushButton::clicked             , this, &Communication::onConnectClicked );
    connect( ui->disconnectPushButton              ,&QPushButton::clicked             , this, &Communication::onDisconnectClicked );

    connect( ui->localVizRadioButton               ,&QRadioButton::clicked            , this, &Communication::onModeClicked );
    connect( ui->remoteVizClientServerRadioButton  ,&QRadioButton::clicked            , this, &Communication::onModeClicked );
    connect( ui->remoteVizInsituRadioButton        ,&QRadioButton::clicked            , this, &Communication::onModeClicked );
    connect( ui->volumeDataFilePathPushButton      ,&QPushButton::clicked             , this, &Communication::onVolumeDataFilePathClicked );
    connect( ui->transferFunctionFilePathPushButton,&QPushButton::clicked             , this, &Communication::onTransferFunctionFilePathClicked );
    connect( ui->settingApplyPushButton            ,&QPushButton::clicked             , this, &Communication::onSettingsApplyClicked );

    connect( ui->transferOperatorApplyPushButton   ,&QPushButton::clicked             , this, &Communication::onTransferOperator );
    connect( ui->chatLineEdit                      ,&QLineEdit::returnPressed         , this, &Communication::onSendChatMessage );
    connect( ui->shareViewPushButton               ,&QPushButton::clicked             , this, &Communication::onShareView );

    connect( m_web_sockets->binary()               ,&QWebSocket::connected            , this, &Communication::onBinaryWebSocketConnected );       // 接続成功(バイナリ)
    connect( m_web_sockets->binary()               ,&QWebSocket::disconnected         , this, &Communication::onBinaryWebSocketDisconnected );    // 接続切断(バイナリ)
    connect( m_web_sockets->binary()               ,&QWebSocket::binaryMessageReceived, this, &Communication::onBinaryWebSocketMessageReceived ); // メッセージ受信(バイナリ)
    connect( m_web_sockets->text()                 ,&QWebSocket::connected            , this, &Communication::onTextWebSocketConnected );         // 接続成功(テキスト)
    connect( m_web_sockets->text()                 ,&QWebSocket::disconnected         , this, &Communication::onTextWebSocketDisconnected );      // 接続切断(テキスト)
    connect( m_web_sockets->text(), &QWebSocket::binaryMessageReceived, this, &Communication::onGlyphRefreshFrame );
    connect( m_web_sockets->text()                 ,&QWebSocket::textMessageReceived  , this, &Communication::onTextWebSocketMessageReceived );   // メッセージ受信(テキスト)

    m_connection_timer.setSingleShot( true );
    m_connection_timer.setInterval( k_connection_timeout_ms );
    connect( &m_connection_timer, &QTimer::timeout, this, [this]() {
        finishServerConnection( false, "The server connection timed out." );
    } );

    m_disconnection_timer.setSingleShot( true );
    m_disconnection_timer.setInterval( k_disconnection_timeout_ms );
    connect( &m_disconnection_timer, &QTimer::timeout, this, [this]() {
        m_web_sockets->binary()->abort();
        m_web_sockets->text()->abort();
        ui->connectPushButton->setEnabled( true );
        const QString message = "The server disconnection timed out.";
        emit updateStatusBarMessage( message );
        emit serverDisconnectionFinished( "disconnection_timeout", message );
    } );
    m_mcp_initialization_timer.setSingleShot( true );
    m_mcp_initialization_timer.setTimerType( Qt::PreciseTimer );
    m_mcp_initialization_timer.setInterval( k_mcp_initialization_timeout_ms );
    connect( &m_mcp_initialization_timer, &QTimer::timeout, this, [this]() {
        // 遅れて届く結果を処理できるよう、要求は応答または切断まで保持する。
        emit mcpInitializationFinished( m_mcp_initialize_request_id, {}, "initialization_timeout",
            "No initialization response arrived in time. The server may still be processing the request." );
    } );
    m_mcp_communication_timer.setSingleShot( true );
    m_mcp_communication_timer.setInterval( k_mcp_communication_timeout_ms );
    connect( &m_mcp_communication_timer, &QTimer::timeout, this, [this]() {
        finishMCPCommunication( {}, "communication_timeout", "Timed out waiting for the server to confirm the communication request." );
    } );
#if QT_VERSION >= QT_VERSION_CHECK( 6, 5, 0 )
    const auto socketError = &QWebSocket::errorOccurred;
#else
    const auto socketError = QOverload<QAbstractSocket::SocketError>::of( &QWebSocket::error );
#endif
    for( auto* socket : { m_web_sockets->binary(), m_web_sockets->text() } )
    {
        connect( socket, socketError, this, [this]() {
            scheduleConnectionFailure( "A server WebSocket failed to connect." );
        } );
    }

    m_share_polygon_object = createDummyPolygonObject( "sharePolygonObject" );
    auto* renderer = new kvs::StochasticPolygonRenderer();
    m_screen->scene()->registerObject( m_share_polygon_object, renderer );
    m_share_polygon_object->hide();
}

Communication::~Communication()
{
    delete ui;
}

void Communication::onUpdateFocus( kvs::Vec3 resultMinObjectCoords, kvs::Vec3 resultMaxObjectCoords )
{
    if( m_share_polygon_object )
    {
        m_share_polygon_object->setMinMaxObjectCoords( resultMinObjectCoords, resultMaxObjectCoords );
        m_share_polygon_object->setMinMaxExternalCoords( resultMinObjectCoords, resultMaxObjectCoords );
    }

    for( const auto& [userID, _] : m_shared_users )
    {
        std::string name = userID + "_SharedGlyph";

        auto* obj = m_screen->scene()->object( name );
        if( obj == nullptr )
        {
            continue;
        }

        obj->setMinMaxObjectCoords( resultMinObjectCoords, resultMaxObjectCoords );
        obj->setMinMaxExternalCoords( resultMinObjectCoords, resultMaxObjectCoords );
    }
}

void Communication::onToggleShowHideSharePoint()
{
    if( !m_web_sockets->isConnected() )
    {
        emit updateStatusBarMessage( k_not_connected_text );
        return;
    }

    if( m_share_polygon_object == nullptr ) { return; }
    const bool toggle = !m_share_polygon_object->isVisible();
    m_share_polygon_object->setVisible( toggle );

    m_web_sockets->text()->sendTextMessage( QJsonDocument( {
                                                          { QString::fromUtf8( Protocol::Key::Event ) , QString::fromUtf8( Protocol::Events::SharePoint ) },
                                                          { QString::fromUtf8( Protocol::Key::Enable ),  toggle },
                                                          }
                                                         ).toJson( QJsonDocument::Compact ) );
}

void Communication::onDrawVRSharePoint( kvs::Real32 CoordArray[ 2 * 3 ], kvs::Real32 DirectionArray[ 2 * 3 ] )
{
    if( !m_web_sockets->isConnected() )
    {
        emit updateStatusBarMessage( k_not_connected_text );
        return;
    }

    const bool visible = m_share_polygon_object->isVisible();

    double x = CoordArray[0];
    double y = CoordArray[1];
    double z = CoordArray[2];

    double dx = DirectionArray[0];
    double dy = DirectionArray[1];
    double dz = DirectionArray[2];

    {
        kvs::Real32 CoordArray[ 1 * 3 ] =
            {
                kvs::Real32( x ),
                kvs::Real32( y ),
                kvs::Real32( z ),
            };

        kvs::Real32 DirectionArray[ 1 * 3 ] =
            {
                kvs::Real32( dx ),
                kvs::Real32( dy ),
                kvs::Real32( dz ),
            };

#ifdef OPENXR_SCREEN
        // シーン全体のサイズを基準にした base_size
        kvs::Vec3 min_coord = m_screen->scene()->objectManager()->minObjectCoord();
        kvs::Vec3 max_coord = m_screen->scene()->objectManager()->maxObjectCoord();

        kvs::Vec3 diag = max_coord - min_coord;
        float scene_size = diag.length();
        float base_size = scene_size * 0.005f; // シーン全体に対する割合

        // 現在のスケーリング値を取得
        kvs::Xform xform = m_screen->scene()->objectManager()->xform();
        float scalingFactor = xform.scaling().x(); // (x,y,z が同じなら x でOK)

        // スケーリングに反比例させることで拡大縮小に依存しないサイズにする
        kvs::Real32 SizeArray[ 1 ] = { base_size / scalingFactor };
#else
        kvs::Xform currentObjectManagerXform = m_screen->scene()->objectManager()->xform(); // 現在のオブジェクトマネージャーのTranslation, Scaling, Rotationを取得する。
        float scalingFactor = 1 / ( currentObjectManagerXform.inverse() * m_screen->scene()->object( m_screen->scene()->numberOfObjects() - 1 )->xform() ).scaling().x();
        kvs::Real32 SizeArray[ 1 ] =
            {
                0.5f * scalingFactor,
            };
#endif

        kvs::UInt8 ColorArray[ 1 * 3 ] =
            {
                0, 255, 0,
            };

        kvs::ValueArray<kvs::Real32> coords   ( CoordArray, 1 * 3 );
        kvs::ValueArray<kvs::Real32> direction( DirectionArray, 1 * 3 );
        kvs::ValueArray<kvs::Real32> size     ( SizeArray, 1 );
        kvs::ValueArray<kvs::UInt8>  colors   ( ColorArray, 1 * 3 );

        kvs::PolygonObject* sharePolygonObject = createArrowGlyph( coords, direction, size, colors );

        if( !sharePolygonObject ) return;

        sharePolygonObject->setName( "sharePolygonObject" );
        sharePolygonObject->setXform( m_screen->scene()->objectManager()->xform() );

        sharePolygonObject->setMinMaxObjectCoords(
            m_screen->scene()->object( "StartPointObject" )->minObjectCoord(),
            m_screen->scene()->object( "StartPointObject" )->maxObjectCoord()
            );
        sharePolygonObject->setMinMaxExternalCoords(
            m_screen->scene()->object( "StartPointObject" )->minExternalCoord(),
            m_screen->scene()->object( "StartPointObject" )->maxExternalCoord()
            );
        sharePolygonObject->setVisible( visible );

        m_screen->scene()->replaceObject( "sharePolygonObject", sharePolygonObject );
        m_share_polygon_object = sharePolygonObject;
    }

    m_web_sockets->text()->sendTextMessage( QJsonDocument( {
                                                             { QString::fromUtf8( Protocol::Key::Event ), QString::fromUtf8( Protocol::Events::SharePoint ) },
                                                             { QString::fromUtf8( Protocol::Key::X )    ,  x },
                                                             { QString::fromUtf8( Protocol::Key::Y )    ,  y },
                                                             { QString::fromUtf8( Protocol::Key::Z )    ,  z },
                                                             { QString::fromUtf8( Protocol::Key::Dx )   , dx },
                                                             { QString::fromUtf8( Protocol::Key::Dy )   , dy },
                                                             { QString::fromUtf8( Protocol::Key::Dz )   , dz }
                                                         }
                                                         ).toJson( QJsonDocument::Compact ) );
}

void Communication::onLoadParameter( const QString& filePath )
{
    qDebug() << __FILE__ << ":" << __func__ << ":" << filePath;
}

void Communication::onSaveParameter( const QString& filePath )
{
    qDebug() << __FILE__ << ":" << __func__ << ":" << filePath;
}

void Communication::webSocketConnected()
{
    if( !m_web_sockets->isConnected() )
    {
        m_is_operator = ( m_operator_id < 0 || m_operator_id == m_user_id );
        emit updateOperatorState( m_is_operator );

        ui->connectPushButton                 ->setEnabled( false );
        ui->disconnectPushButton              ->setEnabled( true );
    }
    else if( m_connection_timer.isActive() && m_user_id >= 0 )
    {
        finishServerConnection( true, {} );
    }
}

void Communication::webSocketDisconnected()
{
    const bool disconnecting = m_disconnection_timer.isActive();
    if( disconnecting && !m_web_sockets->isDisconnected() ) return;

    scheduleConnectionFailure( "A server WebSocket disconnected during connection." );
    if( !m_web_sockets->isConnected() )
    {
        if ( m_netcdf_auxiliary_dialog ) m_netcdf_auxiliary_dialog->close();
        m_pending_initialize = QJsonObject{};
        m_initialized = false;
        m_supports_glyph_refresh = false;
        m_initialization_settings.clear();
        finishMCPInitialization( {}, "server_disconnected", "The server disconnected during initialization." );
        *m_viz_mode = Viz::Mode::Local;
        m_user_id = -1;
        m_operator_id = -1;
        m_logged_in_user_ids.clear();
        m_is_operator = true;

        emit updateServerState( false );
        emit updateOperatorState( m_is_operator );

        ui->localVizRadioButton               ->setEnabled( true );
        ui->remoteVizClientServerRadioButton  ->setEnabled( true );
        ui->remoteVizInsituRadioButton        ->setEnabled( true );

        ui->uniformRadioButton                ->setEnabled( true );
        ui->metropolisRadioButton             ->setEnabled( true );
        ui->rejectionRadioButton              ->setEnabled( true );

        ui->volumeDataFilePathLineEdit        ->setEnabled( true );
        ui->volumeDataFilePathPushButton      ->setEnabled( true );
        ui->transferFunctionFilePathLineEdit  ->setEnabled( true );
        ui->transferFunctionFilePathPushButton->setEnabled( true );
        ui->settingApplyPushButton           ->setEnabled( true );

        ui->addressLineEdit                   ->setEnabled( true );
        ui->connectPushButton                 ->setEnabled( !m_connection_timer.isActive() );
        ui->disconnectPushButton              ->setEnabled( m_connection_timer.isActive() );

        ui->IDLineEdit->clear();
        ui->isOperatorLineEdit->clear();
        ui->textBrowser->clear();
        m_chat_log.clear();
        finishMCPCommunication( {}, "server_disconnected", "The server disconnected during the communication request." );
    }

    if( disconnecting )
    {
        m_disconnection_timer.stop();
        emit serverDisconnectionFinished( {}, {} );
    }
}

void Communication::receiveJoin( const QJsonObject& payload )
{
    const int userID = payload.value( QString::fromUtf8( Protocol::Key::UserID ) ).toInt(); // NOTE:入室者のUserID

    m_logged_in_user_ids.insert( userID );
    appendChatLog( QString( "--- User[%1] Join" ).arg( userID ) );
}

void Communication::receiveLeft( const QJsonObject& payload )
{
    const int userID = payload.value( QString::fromUtf8( Protocol::Key::UserID ) ).toInt(); // NOTE:退出者のUserID

    m_logged_in_user_ids.remove( userID );
    if( m_operator_id == userID ) m_operator_id = -1;
    appendChatLog( QString( "--- User[%1] Left" ).arg( userID ) );

    const std::string objectName = userID + "_SharedGlyph";

    if( m_screen->scene()->object( objectName ) != nullptr )
    {
        m_screen->scene()->removeObject( objectName );
        m_screen->update();
    }

    m_shared_users.erase( userID );
}

void Communication::receiveID( const QJsonObject& payload )
{
    const int userID = payload.value( QString::fromUtf8( Protocol::Key::UserID ) ).toInt( -1 ); // NOTE:自分自身のUserID
    if( userID < 0 ) return;

    m_user_id = userID;
    const auto loggedIn = payload.value( QString::fromUtf8( Protocol::Key::LoggedInUserIDs ) );
    if( loggedIn.isArray() )
    {
        m_logged_in_user_ids.clear();
        for( const auto id : loggedIn.toArray() )
        {
            const int loggedInUserID = id.toInt( -1 );
            if( loggedInUserID >= 0 ) m_logged_in_user_ids.insert( loggedInUserID );
        }
    }
    m_logged_in_user_ids.insert( userID );
    const auto operatorKey = QString::fromUtf8( Protocol::Key::OperatorID );
    if( payload.contains( operatorKey ) ) m_operator_id = payload.value( operatorKey ).toInt( -1 );
    if( m_operator_id >= 0 )
    {
        m_is_operator = ( m_user_id == m_operator_id );
        ui->isOperatorLineEdit->setText( m_is_operator ? "true" : "false" );
        emit updateOperatorState( m_is_operator );
    }
    ui->IDLineEdit->setText( QString::number( userID ) );
    ui->textBrowser->append( QString( "--- Your User ID is [%1]" ).arg( userID ) );
    if( m_web_sockets->isConnected() && m_connection_timer.isActive() )
        finishServerConnection( true, {} );
}

void Communication::receiveOperator( const QJsonObject& payload )
{
    const auto kVizMode    = QString::fromUtf8( Protocol::Key::VizMode );
    const auto kUserID     = QString::fromUtf8( Protocol::Key::UserID );
    const auto kIsOperator = QString::fromUtf8( Protocol::Key::IsOperator );


    emit updateServerState( true );

    if( payload.contains( kVizMode ))
    {
        *m_viz_mode = static_cast<Viz::Mode>( payload.value( kVizMode ).toInt() );
    }

    if( payload.contains( kUserID ) && payload.contains( kIsOperator ) )
    {
        const int userID = payload.value( kUserID ).toInt();           // NOTE:権限があるUserID
        const bool isOperator = payload.value( kIsOperator ).toBool(); // NOTE:操作権限の有無 true: 権限有り, false: 権限無し
        m_operator_id = isOperator ? userID : -1;
        if( m_user_id == userID )
        {
            m_is_operator = isOperator;
            emit updateOperatorState( m_is_operator );
        }
        else
        {
            m_is_operator = false;
            emit updateOperatorState( m_is_operator );
        }
    }

    ui->isOperatorLineEdit->setText( m_is_operator ? "true" : "false" );
    ui->textBrowser->append( m_is_operator ? "--- You have operator privilege"
                                           : "--- You are not operator" );
}

void Communication::receiveTransferOperator( const QJsonObject& payload )
{
    const int oldOperatorID = payload.value( QString::fromUtf8( Protocol::Key::OldOperatorID ) ).toInt( -1 ); // NOTE:以前の操作権ユーザのUserID
    const int newOperatorID = payload.value( QString::fromUtf8( Protocol::Key::NewOperatorID ) ).toInt( -1 ); // NOTE:新しい操作権ユーザのUserID
    if( oldOperatorID < 0 || newOperatorID < 0 ) return;

    m_operator_id = newOperatorID;
    m_is_operator = ( m_user_id == newOperatorID );
    emit updateOperatorState( m_is_operator );

    ui->isOperatorLineEdit->setText( m_is_operator ? "true" : "false" );
    ui->textBrowser->append( QString( "--- Operator change [%1] to [%2]" ).arg( oldOperatorID ).arg( newOperatorID ) );
}

void Communication::receiveChat( const QJsonObject& payload )
{
    const int userID       = payload.value( QString::fromUtf8( Protocol::Key::UserID ) ).toInt();  // NOTE:発言者のUserID
    const QString chatText = payload.value( QString::fromUtf8( Protocol::Key::Text ) ).toString(); // NOTE:チャット内容

    appendChatLog( QString( "User[%1]: %2" ).arg( userID ).arg( chatText ) );
}

// チャットと入退室通知を、Chat Log と取得用の履歴の両方へ同じ順序で追加する。
void Communication::appendChatLog( const QString& entry )
{
    auto* browser = ui->textBrowser;
    auto* scrollBar = browser->verticalScrollBar();
    const bool atBottom = scrollBar->value() == scrollBar->maximum();
    QTextCursor cursor( browser->document() );
    cursor.movePosition( QTextCursor::End );
    if( !cursor.atStart() ) cursor.insertBlock();
    cursor.insertText( entry );
    if( atBottom ) scrollBar->setValue( scrollBar->maximum() );
    m_chat_log.append( entry );
}

// 現在の接続先、初期化状態、成功した初期化要求の設定を返す。
QVariantMap Communication::connectionState() const
{
    const bool connected = m_web_sockets->isConnected();
    const bool initialized = connected && m_initialized;
    return {
        { QString::fromUtf8( Protocol::Key::McpConnectedState ), connected },
        { QString::fromUtf8( Protocol::Key::McpInitialized ), initialized },
        { QString::fromUtf8( Protocol::Key::McpInitializationPending ), connected && !m_pending_initialize.isEmpty() },
        { QString::fromUtf8( Protocol::Key::McpHost ), connected ? QVariant( m_connection_address.host() ) : QVariant{} },
        { QString::fromUtf8( Protocol::Key::McpPort ), connected ? QVariant( m_connection_address.port( m_web_sockets->text()->peerPort() ) ) : QVariant{} },
        { QString::fromUtf8( Protocol::Key::McpInitialization ),
          initialized && !m_initialization_settings.isEmpty() ? QVariant( m_initialization_settings ) : QVariant{} }
    };
}

// 自分の ID、ログイン中の ID 一覧、操作権限者の ID を返す。
QVariantMap Communication::userState() const
{
    const bool connected = m_web_sockets->isConnected();
    auto ids = connected ? m_logged_in_user_ids.values() : QList<int>{};
    std::sort( ids.begin(), ids.end() );
    QVariantList loggedIn;
    for( int id : ids ) loggedIn.append( id );
    return {
        { QString::fromUtf8( Protocol::Key::McpUserId ), connected && m_user_id >= 0 ? QVariant( m_user_id ) : QVariant{} },
        { QString::fromUtf8( Protocol::Key::McpLoggedInUserIds ), loggedIn },
        { QString::fromUtf8( Protocol::Key::McpOperatorId ), connected && m_operator_id >= 0 ? QVariant( m_operator_id ) : QVariant{} }
    };
}

// 現在の Chat Log にあるチャットと入退室通知を表示順で返す。
QStringList Communication::chatLog() const
{
    return m_chat_log;
}

// 既存アイテムを User ID で検索する。該当行がなければ nullptr を返す。
QStandardItem* Communication::shareViewItem( int userID ) const
{
    if( !m_share_view_list_model ) return nullptr;
    for( int row = 0; row < m_share_view_list_model->rowCount(); ++row )
    {
        auto* item = m_share_view_list_model->item( row );
        if( item && item->data( RoleUserID ).toInt() == userID ) return item;
    }
    return nullptr;
}

// 画面に表示されている共有一覧を、モデルの行順で返す。
QVariantList Communication::shareList() const
{
    QVariantList result;
    if( !m_share_view_list_model ) return result;
    for( int row = 0; row < m_share_view_list_model->rowCount(); ++row )
    {
        const auto* item = m_share_view_list_model->item( row );
        if( item ) result.append( shareListEntry( item->data( RoleUserID ).toInt(), item->data( RoleXform ).value<kvs::Xform>() ) );
    }
    return result;
}

// 受信した視点を共有一覧へ反映し、更新した行を返す。
QStandardItem* Communication::receiveShareView( const QJsonObject& payload )
{
    const int userID = payload[QString::fromUtf8( Protocol::Key::UserID )].toInt( -1 );
    const QString userIDStr = QString::number( userID );

    QJsonArray matrixArray = payload[QString::fromUtf8( Protocol::Key::Matrix )].toArray();
    if( userID < 0 || matrixArray.size() != 4 ) return nullptr;
    kvs::Matrix44f mat;
    for( int row = 0; row < 4; ++row )
    {
        QJsonArray row_array = matrixArray.at( row ).toArray();
        if( row_array.size() != 4 ) return nullptr;
        for( int col = 0; col < 4; ++col )
        {
            const auto value = row_array.at( col );
            if( !value.isDouble() || qAbs( value.toDouble() ) > (std::numeric_limits<float>::max)() ) return nullptr;
            mat[row][col] = static_cast<float>( value.toDouble() );
        }
    }

    kvs::Xform recieveXform( mat );

    if( !m_share_view_list_model )
    {
        m_share_view_list_model = new QStandardItemModel( this );
        ui->shareListView->setModel( m_share_view_list_model );
        connect( ui->shareListView, &QListView::doubleClicked, this, &Communication::onItemDoubleClicked );
    }

    const QString label = "User[" + userIDStr + "] View";

    QStandardItem* target_item = shareViewItem( userID );
    if( target_item )
    {
        target_item->setText( label );
        target_item->setData( QVariant::fromValue( recieveXform ), RoleXform );
        target_item->setData( userID, RoleUserID );
    }
    else
    {
        target_item = new QStandardItem( label );
        target_item->setData( QVariant::fromValue( recieveXform ), RoleXform );
        target_item->setData( userID, RoleUserID );
        target_item->setFlags( target_item->flags() & ~Qt::ItemIsEditable );
        m_share_view_list_model->appendRow( target_item );
    }
    return target_item;
}

void Communication::receiveSharePoint( const QJsonObject& payload )
{
    // NOTE:PlotOverLineEditorがnullptrじゃない場合のみ機能します。
    const int userID = payload[QString::fromUtf8( Protocol::Key::UserID )].toInt(); // NOTE:着目点共有を行ったUserID
    m_shared_users.emplace( userID, false );

    // Enable
    if( payload.contains( QString::fromUtf8( Protocol::Key::Enable ) ) )
    {
        const bool enable = payload[QString::fromUtf8( Protocol::Key::Enable )].toBool();

        auto it = m_shared_users.find( userID );
        if( it != m_shared_users.end() )
        {
            it->second = enable;
        }

        auto* obj = m_screen->scene()->object( userID + "_SharedGlyph" );
        if( obj == nullptr )
        {
            return;
        }

        if( enable ) { obj->show(); }
        else         { obj->hide(); }

        m_screen->update();
        return;
    }

    // XYZD
    const kvs::Vec3 startPointMinObjectCoords = m_screen->scene()->object( "StartPointObject" )->minObjectCoord();
    const kvs::Vec3 startPointMaxObjectCoords = m_screen->scene()->object( "StartPointObject" )->maxObjectCoord();
    if( startPointMinObjectCoords == startPointMaxObjectCoords ) { return; }

    const auto kX  = QString::fromUtf8( Protocol::Key::X );
    const auto kY  = QString::fromUtf8( Protocol::Key::Y );
    const auto kZ  = QString::fromUtf8( Protocol::Key::Z );
    const auto kDx = QString::fromUtf8( Protocol::Key::Dx );
    const auto kDy = QString::fromUtf8( Protocol::Key::Dy );
    const auto kDz = QString::fromUtf8( Protocol::Key::Dz );

    if( !payload.contains( kX )  ||
        !payload.contains( kY )  ||
        !payload.contains( kZ )  ||
        !payload.contains( kDx ) ||
        !payload.contains( kDy ) ||
        !payload.contains( kDz ) )
    {
        return;
    }

    const double x  = payload[kX].toDouble();
    const double y  = payload[kY].toDouble();
    const double z  = payload[kZ].toDouble();
    const double dx = payload[kDx].toDouble();
    const double dy = payload[kDy].toDouble();
    const double dz = payload[kDz].toDouble();

    {
        {
            kvs::Real32 CoordArray[ 1 * 3 ] =
                {
                    kvs::Real32( x ),
                    kvs::Real32( y ),
                    kvs::Real32( z ),
                };

            kvs::Real32 DirectionArray[ 1 * 3 ] =
                {
                    kvs::Real32( dx ),
                    kvs::Real32( dy ),
                    kvs::Real32( dz ),
                };

#ifdef OPENXR_SCREEN
            // シーン全体のサイズを基準にした base_size
            kvs::Vec3 min_coord = m_screen->scene()->objectManager()->minObjectCoord();
            kvs::Vec3 max_coord = m_screen->scene()->objectManager()->maxObjectCoord();

            kvs::Vec3 diag = max_coord - min_coord;
            float scene_size = diag.length();
            float base_size = scene_size * 0.005f; // シーン全体に対する割合

            // 現在のスケーリング値を取得
            kvs::Xform xform = m_screen->scene()->objectManager()->xform();
            float scalingFactor = xform.scaling().x(); // (x,y,z が同じなら x でOK)

            // スケーリングに反比例させることで拡大縮小に依存しないサイズにする
            kvs::Real32 SizeArray[ 1 ] = { base_size / scalingFactor };
#else
            kvs::Xform currentObjectManagerXform = m_screen->scene()->objectManager()->xform(); // 現在のオブジェクトマネージャーのTranslation, Scaling, Rotationを取得する。
            float scalingFactor = 1 / ( currentObjectManagerXform.inverse() * m_screen->scene()->object( m_screen->scene()->numberOfObjects() - 1 )->xform() ).scaling().x();
            kvs::Real32 SizeArray[ 1 ] =
                {
                    0.5f * scalingFactor,
                };
#endif

            kvs::UInt8 ColorArray[ 1 * 3 ] =
                {
                    0, 255, 0,
                };

            kvs::ValueArray<kvs::Real32> coords   ( CoordArray, 1 * 3 );
            kvs::ValueArray<kvs::Real32> direction( DirectionArray, 1 * 3 );
            kvs::ValueArray<kvs::Real32> size     ( SizeArray, 1 );
            kvs::ValueArray<kvs::UInt8>  colors   ( ColorArray, 1 * 3 );

            kvs::PolygonObject* sharePolygonObject = createArrowGlyph( coords, direction, size, colors );

            if( !sharePolygonObject ) return;

            if( m_screen->scene()->object( userID + "_SharedGlyph" ) == nullptr )
            {
                kvs::PolygonObject* sharedPolygon = createArrowGlyph( coords, direction, size, colors );
                sharedPolygon->setName( userID + "_SharedGlyph" );
                sharedPolygon->setXform( m_screen->scene()->objectManager()->xform() );
                sharedPolygon->setMinMaxObjectCoords( startPointMinObjectCoords, startPointMaxObjectCoords );
                sharedPolygon->setMinMaxExternalCoords( startPointMinObjectCoords, startPointMaxObjectCoords );
                sharedPolygon->setVisible( m_shared_users.at( userID ) );

                kvs::StochasticPolygonRenderer* renderer = new kvs::StochasticPolygonRenderer();
                m_screen->registerObject( sharedPolygon, renderer );
                m_screen->update();
            }
            else
            {
                const bool visible = m_screen->scene()->object( userID + "_SharedGlyph" )->isVisible();
                kvs::PolygonObject* sharedPolygon = createArrowGlyph( coords, direction, size, colors );
                sharedPolygon->setName( userID + "_SharedGlyph" );
                sharedPolygon->setXform( m_screen->scene()->objectManager()->xform() );
                sharedPolygon->setMinMaxObjectCoords( startPointMinObjectCoords, startPointMaxObjectCoords );
                sharedPolygon->setMinMaxExternalCoords( startPointMinObjectCoords, startPointMaxObjectCoords );
                sharedPolygon->setVisible( visible );
                m_screen->scene()->replaceObject( userID + "_SharedGlyph", sharedPolygon );

                m_screen->update();
            }
        }
    }
}

void Communication::updateVizMode()
{
    // NOTE:Unuse
}

void Communication::onConnectClicked()
{
    connectToServer();
}

// 設定済みの接続先を使い、ipAddress が指定された場合はホスト部分を置き換えて接続する。
// 結果は serverConnectionFinished で通知する。
void Communication::connectToServer( const QString& ipAddress )
{
    if( m_disconnection_timer.isActive() )
    {
        emit serverConnectionFinished( false, "disconnection_in_progress", "A server disconnection is in progress." );
        return;
    }

    if( m_connection_timer.isActive() )
    {
        emit serverConnectionFinished( false, "connection_in_progress", "A server connection is already in progress." );
        return;
    }

    if( ipAddress.isEmpty() && m_web_sockets->isConnected() )
    {
        emit updateStatusBarMessage( "Already connected." );
        emit serverConnectionFinished( true, {}, {} );
        return;
    }

    QUrl address( ui->addressLineEdit->text(), QUrl::StrictMode ); // FIXME:wssで接続できません。SSL対応が必要かもしれません
    if( !ipAddress.isEmpty() )
    {
        QHostAddress ip;
        if( !ip.setAddress( ipAddress ) || ipAddress != ipAddress.trimmed() ||
            ( ip.protocol() == QAbstractSocket::IPv4Protocol && ip.toString() != ipAddress ) )
        {
            emit serverConnectionFinished( false, "invalid_arguments", "ip_address must be an IPv4 or IPv6 address." );
            return;
        }
        address.setHost( ip.toString() );
    }

    if( m_web_sockets->isConnected() )
    {
        if( address == m_connection_address )
        {
            emit serverConnectionFinished( true, {}, {} );
        }
        else
        {
            emit serverConnectionFinished( false, "already_connected", "Already connected to a different server address." );
        }
        return;
    }

    if( !address.isValid() || address.host().isEmpty() ||
        ( address.scheme() != "ws" && address.scheme() != "wss" ) )
    {
        const QString message = "The configured server address is invalid.";
        emit updateStatusBarMessage( message );
        emit serverConnectionFinished( false, {}, message );
        return;
    }

    for( auto* socket : { m_web_sockets->binary(), m_web_sockets->text() } )
    {
        if( socket->state() != QAbstractSocket::UnconnectedState ) socket->abort();
    }

    m_user_uuid = QUuid::createUuid().toString( QUuid::WithoutBraces );
    m_connection_address = address;
    QUrlQuery query( address );
    query.removeAllQueryItems( "uuid" );
    query.addQueryItem( "uuid", m_user_uuid );
    address.setQuery( query );
    QUrl binaryAddress = address;
    QUrl textAddress = address;
    const QString path = address.path( QUrl::FullyEncoded );
    binaryAddress.setPath( path + "/binary", QUrl::StrictMode );
    textAddress.setPath( path + "/text", QUrl::StrictMode );

    ui->connectPushButton->setEnabled( false );
    ui->disconnectPushButton->setEnabled( true );
    m_connection_timer.start();
    emit updateStatusBarMessage( "Connecting to " + m_connection_address.toDisplayString( QUrl::RemoveUserInfo ) );
    m_web_sockets->binary()->open( binaryAddress );
    if( m_connection_timer.isActive() ) m_web_sockets->text()->open( textAddress );
}

// ソケットの通知処理が終わった後、同じ接続試行が継続中の場合だけ失敗を処理する。
void Communication::scheduleConnectionFailure( const QString& message )
{
    if( !m_connection_timer.isActive() ) return;

    const QString attempt = m_user_uuid;
    QTimer::singleShot( 0, this, [this, attempt, message]() {
        if( m_connection_timer.isActive() && m_user_uuid == attempt )
        {
            finishServerConnection( false, message );
        }
    } );
}

// 接続試行を完了する。失敗時は両ソケットを中断してから結果を通知する。
void Communication::finishServerConnection( bool connected, const QString& message )
{
    m_connection_timer.stop();
    if( !connected )
    {
        m_user_uuid.clear();
        m_connection_address.clear();
        m_web_sockets->binary()->abort();
        m_web_sockets->text()->abort();
        ui->connectPushButton->setEnabled( true );
        ui->disconnectPushButton->setEnabled( false );
        emit updateStatusBarMessage( message );
    }
    emit serverConnectionFinished( connected, {}, message );
}

void Communication::onDisconnectClicked()
{
    disconnectFromServer();
}

// 接続試行を取り消すか両ソケットを閉じ、切断結果を通知する。
// すでに切断処理中の場合も同じ完了通知を使う。
void Communication::disconnectFromServer()
{
    if( m_disconnection_timer.isActive() ) return;

    if( m_connection_timer.isActive() )
    {
        finishServerConnection( false, "The server connection was canceled." );
    }

    if( m_web_sockets->isDisconnected() )
    {
        emit serverDisconnectionFinished( {}, {} );
        return;
    }

    m_user_uuid.clear();
    ui->connectPushButton->setEnabled( false );
    ui->disconnectPushButton->setEnabled( false );
    m_disconnection_timer.start();
    emit updateStatusBarMessage( "Disconnect." );
    m_web_sockets->closeAll();
    if( m_disconnection_timer.isActive() && m_web_sockets->isDisconnected() ) webSocketDisconnected();
}

void Communication::onModeClicked()
{
    const bool in_situ = ui->remoteVizInsituRadioButton->isChecked();
    auto setupPathInput = [&]( QLineEdit* edit, QPushButton* button, const QString& placeholder, bool enabled, bool clear )
    {
        if( clear ) { edit->clear(); }
        edit->setPlaceholderText( placeholder );
        edit->setEnabled( enabled );
        button->setEnabled( enabled );
    };

    if( in_situ )
    {
        const QString msg = "It is not required for In-Situ.";

        setupPathInput( ui->volumeDataFilePathLineEdit      , ui->volumeDataFilePathPushButton      , msg, /*enabled=*/false, /*clear=*/true );
        setupPathInput( ui->transferFunctionFilePathLineEdit, ui->transferFunctionFilePathPushButton, msg, /*enabled=*/false, /*clear=*/true );
    }
    else
    {
        setupPathInput( ui->volumeDataFilePathLineEdit      , ui->volumeDataFilePathPushButton      , "e.g., path/to/sample.pfi (or .pfl) (required)", /*enabled=*/true, /*clear=*/false );
        setupPathInput( ui->transferFunctionFilePathLineEdit, ui->transferFunctionFilePathPushButton, "e.g., path/to/sample.json (optional)" , /*enabled=*/true, /*clear=*/false );
    }
}

void Communication::onVolumeDataFilePathClicked()
{
    const QString filePath = QFileDialog::getOpenFileName( this, tr( "Load Volume Data File" ), QString(), tr( "Volume Data File (*.pfi *.pfl);;All Files (*)" ) );
    if( filePath.isEmpty() ) { return; }
    ui->volumeDataFilePathLineEdit->setText( filePath );
}

void Communication::onTransferFunctionFilePathClicked()
{
    const QString filePath = QFileDialog::getOpenFileName( this, tr( "Load Transfer Function File" ), QString(), tr( "Transfer Function File (*.json *.JSON)" ) );
    if( filePath.isEmpty() ) { return; }
    ui->transferFunctionFilePathLineEdit->setText( filePath );
}

void Communication::onSettingsApplyClicked()
{
    if( m_web_sockets->isConnected() && !m_initialized && m_pending_initialize.isEmpty() )
    {
        // NOTE:モードが選択されていない場合は警告
        if( !ui->localVizRadioButton             ->isChecked() &&
            !ui->remoteVizClientServerRadioButton->isChecked() &&
            !ui->remoteVizInsituRadioButton      ->isChecked() )
        {
            emit updateStatusBarMessage( "Please select a visualization mode." );
            return;
        }

        if( ui->localVizRadioButton->isChecked() )                   *m_viz_mode = Viz::Mode::LocalClientAndServer;
        else if( ui->remoteVizClientServerRadioButton->isChecked() ) *m_viz_mode = Viz::Mode::RemoteClientAndServer;
        else if( ui->remoteVizInsituRadioButton->isChecked() )       *m_viz_mode = Viz::Mode::RemoteInSitu;

        startInitialize( *m_viz_mode, selectedSamplingType(), ui->volumeDataFilePathLineEdit->text(),
                         ui->transferFunctionFilePathLineEdit->text() );
    }
}

// 画面で選択されたサンプリングタイプを返す。未選択の場合は Uniform を返す。
Communication::SamplingType Communication::selectedSamplingType() const
{
    if( ui->metropolisRadioButton->isChecked() ) return SamplingType::Metropolis;
    if( ui->rejectionRadioButton->isChecked() ) return SamplingType::Rejection;
    return SamplingType::Uniform;
}

// 接続状態を確認し、省略された設定を画面から補って MCP の初回導通を開始する。
// requestedVolumePath と requestedTransferFunctionPath は、空文字列で引数の省略を表す。
void Communication::initializeFromMCP( const QString& requestId, std::optional<Viz::Mode> requestedMode,
                                       std::optional<SamplingType> requestedSamplingType,
                                       const QString& requestedVolumePath, const QString& requestedTransferFunctionPath,
                                       const QString& camConnectivityPath, const QString& slacModePattern )
{
    if( !m_web_sockets->isConnected() || m_connection_timer.isActive() || m_disconnection_timer.isActive() )
    {
        emit mcpInitializationFinished( requestId, {}, "not_connected", "Connect to the PBVR server before initializing." );
        return;
    }
    if( m_initialized )
    {
        emit mcpInitializationFinished( requestId, {}, "already_initialized", "This connection is already initialized." );
        return;
    }
    if( !m_pending_initialize.isEmpty() )
    {
        emit mcpInitializationFinished( requestId, {}, "initialization_in_progress", "Initialization is already in progress." );
        return;
    }

    const QString volumePath = requestedVolumePath.isEmpty() ?
        ui->volumeDataFilePathLineEdit->text() : requestedVolumePath;
    if( volumePath.trimmed().isEmpty() )
    {
        emit mcpInitializationFinished( requestId, {}, "invalid_arguments",
            "Specify volume_data_file_path or set the volume data file path in the Communication panel." );
        return;
    }

    const auto mode = requestedMode.value_or( ui->remoteVizInsituRadioButton->isChecked() ?
        Viz::Mode::RemoteInSitu : Viz::Mode::RemoteClientAndServer );
    const auto samplingType = requestedSamplingType.value_or( selectedSamplingType() );
    QString transferFunctionPath = requestedTransferFunctionPath.isEmpty() ?
        ui->transferFunctionFilePathLineEdit->text() : requestedTransferFunctionPath;
    if( transferFunctionPath.trimmed().isEmpty() ) transferFunctionPath.clear();

    ui->remoteVizClientServerRadioButton->setChecked( mode == Viz::Mode::RemoteClientAndServer );
    ui->remoteVizInsituRadioButton->setChecked( mode == Viz::Mode::RemoteInSitu );
    ui->uniformRadioButton->setChecked( samplingType == SamplingType::Uniform );
    ui->metropolisRadioButton->setChecked( samplingType == SamplingType::Metropolis );
    ui->rejectionRadioButton->setChecked( samplingType == SamplingType::Rejection );
    ui->volumeDataFilePathLineEdit->setText( volumePath );
    ui->transferFunctionFilePathLineEdit->setText( transferFunctionPath );

    m_mcp_initialize_request_id = requestId;
    m_mcp_initialization_timer.start();
    startInitialize( mode, samplingType, volumePath, transferFunctionPath, camConnectivityPath, slacModePattern );
}

// 指定された導通設定と、新規オブジェクトおよび応答照合用の UUID をサーバへ送る。
void Communication::startInitialize( Viz::Mode mode, SamplingType samplingType,
                                     const QString& volumePath, const QString& transferFunctionPath,
                                     const QString& camConnectivityPath, const QString& slacModePattern )
{
    const auto pointObjectFormat = mode == Viz::Mode::RemoteInSitu ?
        ObjectInfoExtractor::Format::InsituServerPointObject :
        ObjectInfoExtractor::Format::ClientServerPointObject;
    const QJsonArray uuids{ QUuid::createUuid().toString( QUuid::WithoutBraces ),
                            QUuid::createUuid().toString( QUuid::WithoutBraces ) };
    const QJsonArray formats{ pointObjectFormat, ObjectInfoExtractor::Format::ServerGlyphObject };
    m_pending_initialize = QJsonObject{
        { QString::fromUtf8( Protocol::Key::Event ), QString::fromUtf8( Protocol::Events::Initialize ) },
        { QString::fromUtf8( Protocol::Key::VizMode ), static_cast<int>( mode ) },
        { QString::fromUtf8( Protocol::Key::SamplingType ), static_cast<int>( samplingType ) },
        { QString::fromUtf8( Protocol::Key::VolumeDataFilePath ), volumePath },
        { QString::fromUtf8( Protocol::Key::TransferFunctionFilePath ), transferFunctionPath },
        { QString::fromUtf8( Protocol::Key::UUID ), uuids },
        { QString::fromUtf8( Protocol::Key::Format ), formats },
        { QString::fromUtf8( Protocol::Key::IsDisplay ), true },
        { QString::fromUtf8( Protocol::Key::RequestId ), QUuid::createUuid().toString( QUuid::WithoutBraces ) }
    };
    if( !camConnectivityPath.isEmpty() )
        m_pending_initialize[QString::fromUtf8( Protocol::Key::CamConnectivityFilePath )] = camConnectivityPath;
    if( !slacModePattern.isEmpty() )
        m_pending_initialize[QString::fromUtf8( Protocol::Key::SlacModeFilePattern )] = slacModePattern;
    setSettingsEnabled( false );
    sendPendingInitialize();
}

// 待機中の MCP 要求に結果を通知し、タイムアウト済みの要求は通知せずに破棄する。
void Communication::finishMCPInitialization( const QString& pointObjectUuid, const QString& code,
                                             const QString& message )
{
    const QString requestId = m_mcp_initialize_request_id;
    m_mcp_initialize_request_id.clear();
    if( !m_mcp_initialization_timer.isActive() ) return;
    m_mcp_initialization_timer.stop();
    emit mcpInitializationFinished( requestId, pointObjectUuid, code, message );
}

void Communication::sendPendingInitialize()
{
    if ( m_pending_initialize.isEmpty() || !m_web_sockets->isConnected() ) return;
    const QString message = QString::fromUtf8(
        QJsonDocument( m_pending_initialize ).toJson( QJsonDocument::Compact ) );
    if( m_web_sockets->text()->sendTextMessage( message ) <= 0 )
    {
        const QString error = "Failed to send the initialization request.";
        if( m_netcdf_auxiliary_dialog ) m_netcdf_auxiliary_dialog->setError( error );
        else
        {
            m_pending_initialize = QJsonObject{};
            setSettingsEnabled( !m_initialized );
        }
        emit updateStatusBarMessage( error );
        finishMCPInitialization( {}, "initialization_send_failed", error );
        return;
    }
    emit textMessageSent( message );
}

void Communication::setSettingsEnabled( bool enabled )
{
    ui->localVizRadioButton->setEnabled( enabled );
    ui->remoteVizClientServerRadioButton->setEnabled( enabled );
    ui->remoteVizInsituRadioButton->setEnabled( enabled );
    ui->uniformRadioButton->setEnabled( enabled );
    ui->metropolisRadioButton->setEnabled( enabled );
    ui->rejectionRadioButton->setEnabled( enabled );
    ui->volumeDataFilePathLineEdit->setEnabled( enabled );
    ui->volumeDataFilePathPushButton->setEnabled( enabled );
    ui->transferFunctionFilePathLineEdit->setEnabled( enabled );
    ui->transferFunctionFilePathPushButton->setEnabled( enabled );
    ui->settingApplyPushButton->setEnabled( enabled && !m_initialized );
    ui->addressLineEdit->setEnabled( enabled );
    ui->connectPushButton->setEnabled( enabled && !m_web_sockets->isConnected() );
    ui->disconnectPushButton->setEnabled( m_web_sockets->isConnected() );
}

void Communication::showNetcdfAuxiliaryDialog(
    NetcdfAuxiliaryFileDialog::Kind kind, const QString& error )
{
    if ( !m_netcdf_auxiliary_dialog )
    {
        m_netcdf_auxiliary_dialog =
            new NetcdfAuxiliaryFileDialog( kind, *m_viz_mode, m_web_sockets, this );
        m_netcdf_auxiliary_dialog->setAttribute( Qt::WA_DeleteOnClose );
        connect( m_netcdf_auxiliary_dialog, &QObject::destroyed, this, [this]() {
            m_netcdf_auxiliary_dialog = nullptr;
        } );
        connect( m_netcdf_auxiliary_dialog, &QDialog::rejected, this, [this]() {
            m_pending_initialize = QJsonObject{};
            setSettingsEnabled( true );
        } );
        m_netcdf_auxiliary_dialog->setSubmitHandler( [this, kind]( const QString& path ) {
            const auto key = kind == NetcdfAuxiliaryFileDialog::Kind::CamConnectivity
                                 ? Protocol::Key::CamConnectivityFilePath
                                 : Protocol::Key::SlacModeFilePattern;
            m_pending_initialize[QString::fromUtf8( key )] = path;
            sendPendingInitialize();
        } );
        m_netcdf_auxiliary_dialog->show();
    }
    if ( !error.isEmpty() ) m_netcdf_auxiliary_dialog->setError( error );
    m_netcdf_auxiliary_dialog->raise();
    m_netcdf_auxiliary_dialog->activateWindow();
}

void Communication::onBinaryWebSocketConnected()
{
    webSocketConnected();
}

void Communication::onBinaryWebSocketDisconnected()
{
    webSocketDisconnected();
}

void Communication::onBinaryWebSocketMessageReceived( const QByteArray& binary )
{
    qDebug() << "[Client][Binary] received bytes =" << binary.size();
    emit unpack( binary );
}

// 要求 ID と本体を同じメッセージから読み取り、従来の配信データと分けて通知する。
void Communication::onGlyphRefreshFrame( const QByteArray& frame )
{
    using namespace Protocol::GlyphRefresh;
    if( !m_supports_glyph_refresh || frame.size() < static_cast<qsizetype>( LengthOffset ) ||
        std::string_view( frame.constData(), Magic.size() ) != Magic ) return;

    const std::string_view id( frame.constData() + RequestIdOffset, RequestIdSize );
    if( !isRequestId( id ) ) return;
    const auto requestId = QString::fromLatin1( id.data(), id.size() );
    if( frame.size() < static_cast<qsizetype>( HeaderSize ) ||
        static_cast<unsigned char>( frame.at( Magic.size() ) ) != Version ||
        qFromBigEndian<quint64>( frame.constData() + LengthOffset ) !=
            static_cast<quint64>( frame.size() - static_cast<qsizetype>( HeaderSize ) ) )
    {
        emit glyphRefreshFailed( requestId, "Invalid Glyph refresh frame." );
        return;
    }
    emit glyphRefreshData( requestId, frame.mid( HeaderSize ) );
}

void Communication::onTextWebSocketConnected()
{
    webSocketConnected();
}

void Communication::onTextWebSocketDisconnected()
{
    webSocketDisconnected();
}

void Communication::onTransferOperator()
{
    if( !checkCommunicationConnection( {} ) ) return;

    bool isValid = false;
    int targetID = ui->transferOperatorIDlineEdit->text().toInt( &isValid );

    if( !isValid )
    {
        emit updateStatusBarMessage( "Invalid ID." );
        return;
    }

    transferOperator( targetID );
}

void Communication::onSendChatMessage()
{
    if( sendChat( ui->chatLineEdit->text().trimmed() ) ) ui->chatLineEdit->clear();
}

void Communication::onItemDoubleClicked(const QModelIndex& index)
{
    applyShareView( index );
}

// 指定した利用者の行に保存済みの視点を、現在の画面へ適用する。
Communication::ApplyShareViewResult Communication::applyShareView( int userID )
{
    const auto* item = shareViewItem( userID );
    if( !item ) return ApplyShareViewResult::NotFound;
    return applyShareView( item->index() ) ? ApplyShareViewResult::Applied : ApplyShareViewResult::Failed;
}

// 共有行の変換行列をシーン全体に適用し、オブジェクトマネージャーから適用値を読み戻す。
bool Communication::applyShareView( const QModelIndex& index )
{
    const QVariant data = index.data( RoleXform );
    if( !data.canConvert<kvs::Xform>() ) return false;
    const auto xform = data.value<kvs::Xform>();
    auto* scene = m_screen->scene();
    auto* manager = scene->objectManager();
    const int activeID = manager->activeObjectID();
    manager->releaseActiveObject();
    m_screen->reset();

    // 非一様スケールを含む場合も共有時の変換順を保てるよう、保存した行列をそのまま合成する。
    const auto* ids = scene->IDManager();
    QSet<int> transformed;
    for( std::size_t i = 0; i < ids->size(); ++i )
    {
        const int id = ids->id( i ).first;
        if( transformed.contains( id ) ) continue;
        if( auto* object = manager->object( id ) ) object->multiplyXform( xform );
        transformed.insert( id );
    }
    manager->setXform( xform );
    if( activeID >= 0 ) manager->setActiveObject( activeID );
    m_screen->update();
    return manager->xform().toMatrix() == xform.toMatrix();
}

void Communication::onShareView()
{
    shareView();
}

// サーバーで User ID が割り当て済みで、Communication の要求を送信できるか確認する。
bool Communication::checkCommunicationConnection( const QString& requestId )
{
    if( m_web_sockets->isConnected() && !m_disconnection_timer.isActive() && m_user_id >= 0 ) return true;
    reportCommunicationError( requestId, "not_connected", k_not_connected_text );
    return false;
}

// エラーを GUI のステータスバーまたは対応する MCP 要求へ返す。
void Communication::reportCommunicationError( const QString& requestId, const QString& code, const QString& message )
{
    if( requestId.isEmpty() ) emit updateStatusBarMessage( message );
    else emit mcpCommunicationFinished( requestId, {}, code, message );
}

// 操作権限を確認し、指定された利用者への移譲をサーバーへ要求する。
void Communication::transferOperator( int targetID, const QString& requestId )
{
    if( !checkCommunicationConnection( requestId ) ) return;
    if( m_operator_id != m_user_id )
    {
        reportCommunicationError( requestId, "permission_denied", "You are not the operator." );
        return;
    }
    if( targetID < 0 || targetID == m_user_id )
    {
        reportCommunicationError( requestId, "invalid_arguments", targetID < 0 ? "Invalid ID." : "You cannot transfer yourself." );
        return;
    }
    sendCommunication( {
        { QString::fromUtf8( Protocol::Key::Event ), QString::fromUtf8( Protocol::Events::TransferOperator ) },
        { QString::fromUtf8( Protocol::Key::TargetID ), targetID }
    }, requestId );
}

// チャット本文をサーバーへ送り、送信を受け付けたかを返す。
bool Communication::sendChat( const QString& text, const QString& requestId )
{
    if( !checkCommunicationConnection( requestId ) ) return false;
    if( text.trimmed().isEmpty() )
    {
        if( !requestId.isEmpty() ) reportCommunicationError( requestId, "invalid_arguments", "Specify a nonempty chat message." );
        return false;
    }
    return sendCommunication( {
        { QString::fromUtf8( Protocol::Key::Event ), QString::fromUtf8( Protocol::Events::Chat ) },
        { QString::fromUtf8( Protocol::Key::Text ), text }
    }, requestId );
}

// 呼び出し時の画面の変換行列をサーバーへ送って共有する。
void Communication::shareView( const QString& requestId )
{
    if( !checkCommunicationConnection( requestId ) ) return;
    const auto matrix = m_screen->scene()->objectManager()->xform().toMatrix();
    sendCommunication( {
        { QString::fromUtf8( Protocol::Key::Event ), QString::fromUtf8( Protocol::Events::ShareView ) },
        { QString::fromUtf8( Protocol::Key::Matrix ), QJsonArray::fromVariantList( MCPState::matrix( matrix ) ) }
    }, requestId );
}

// MCP からの送信に WebSocket 用の要求 ID を付け、対応する応答の待機を開始する。
bool Communication::sendCommunication( QJsonObject payload, const QString& requestId )
{
    if( !requestId.isEmpty() )
    {
        if( !m_mcp_communication_request_id.isEmpty() )
        {
            reportCommunicationError( requestId, "communication_in_progress", "A communication request is already pending." );
            return false;
        }
        payload.insert( QString::fromUtf8( Protocol::Key::RequestId ), QUuid::createUuid().toString( QUuid::WithoutBraces ) );
        m_mcp_communication_request_id = requestId;
        m_mcp_communication_request = payload;
        m_mcp_communication_timer.start();
    }

    const QString message = QString::fromUtf8( QJsonDocument( payload ).toJson( QJsonDocument::Compact ) );
    if( m_web_sockets->text()->sendTextMessage( message ) > 0 ) return true;
    const QString error = "Could not send the communication request to the server.";
    if( requestId.isEmpty() ) emit updateStatusBarMessage( error );
    else finishMCPCommunication( {}, "communication_send_failed", error );
    return false;
}

// 受信内容を GUI に反映し、今回の MCP 要求に対応する適用結果だけを返す。
void Communication::receiveCommunication( const QString& event, const QJsonObject& payload )
{
    const auto idKey = QString::fromUtf8( Protocol::Key::RequestId );
    const auto status = payload.value( QString::fromUtf8( Protocol::Key::Status ) );
    const bool matches = !m_mcp_communication_request_id.isEmpty() &&
        payload.value( idKey ) == m_mcp_communication_request.value( idKey ) &&
        event == m_mcp_communication_request.value( QString::fromUtf8( Protocol::Key::Event ) ).toString();

    if( payload.contains( idKey ) && !status.toBool() )
    {
        if( matches )
        {
            const QString message = payload.value( QString::fromUtf8( Protocol::Key::Message ) ).toString();
            finishMCPCommunication( {}, "communication_rejected", message.isEmpty() ? "The server rejected the communication request." : message );
        }
        return;
    }

    const auto userIDKey = QString::fromUtf8( Protocol::Key::UserID );
    const int userID = payload.value( userIDKey ).toInt( -1 );
    QVariantMap result;
    if( event == QString::fromUtf8( Protocol::Events::TransferOperator ) )
    {
        receiveTransferOperator( payload );
        const int targetID = m_mcp_communication_request.value( QString::fromUtf8( Protocol::Key::TargetID ) ).toInt( -1 );
        const auto newOperatorKey = QString::fromUtf8( Protocol::Key::NewOperatorID );
        if( matches && targetID == m_operator_id && payload.value( newOperatorKey ).toInt( -1 ) == targetID &&
            payload.value( QString::fromUtf8( Protocol::Key::OldOperatorID ) ).toInt( -1 ) == m_user_id )
            result.insert( newOperatorKey, m_operator_id );
    }
    else if( event == QString::fromUtf8( Protocol::Events::Chat ) )
    {
        const auto textKey = QString::fromUtf8( Protocol::Key::Text );
        const auto text = payload.value( textKey );
        const auto count = m_chat_log.size();
        receiveChat( payload );
        if( matches && userID == m_user_id && text == m_mcp_communication_request.value( textKey ) &&
            m_chat_log.size() == count + 1 )
            result = { { userIDKey, userID }, { textKey, text.toString() } };
    }
    else
    {
        const auto* item = receiveShareView( payload );
        if( matches && item && item->data( RoleUserID ).toInt() == m_user_id )
        {
            const auto xform = item->data( RoleXform ).value<kvs::Xform>();
            const auto matrix = QJsonArray::fromVariantList( MCPState::matrix( xform.toMatrix() ) );
            if( matrix == m_mcp_communication_request.value( QString::fromUtf8( Protocol::Key::Matrix ) ).toArray() )
                result = shareListEntry( m_user_id, xform );
        }
    }
    if( !matches ) return;
    if( result.isEmpty() ) finishMCPCommunication( {}, "communication_apply_failed", "The requested communication change could not be confirmed in the client." );
    else finishMCPCommunication( result );
}

// 待機中の MCP 要求を完了し、応答データまたはエラーを返す。
void Communication::finishMCPCommunication( const QVariantMap& result, const QString& code, const QString& message )
{
    if( m_mcp_communication_request_id.isEmpty() ) return;
    const auto requestId = m_mcp_communication_request_id;
    m_mcp_communication_timer.stop();
    m_mcp_communication_request_id.clear();
    m_mcp_communication_request = {};
    emit mcpCommunicationFinished( requestId, result, code, message );
}

void Communication::onTextWebSocketMessageReceived( const QString& receivedMessage )
{
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson( receivedMessage.toUtf8(), &parseError );

    if( parseError.error != QJsonParseError::NoError )
    {
        emit updateStatusBarMessage( tr( "Invalid JSON received. (%1)" ).arg( parseError.errorString() ) );
        return;
    }

    if( !doc.isObject() )
    {
        emit updateStatusBarMessage( tr( "Invalid message format received." ) );
        return;
    }

    const QJsonObject obj = doc.object();

    const QString kEvent = QString::fromUtf8( Protocol::Key::Event );
    if( !obj.contains( kEvent ) )
    {
        emit updateStatusBarMessage( tr( "Unknown event received. Please check that the client and server versions match." ) );
        return;
    }

    // NOTE:以下でイベント判定を行う
    const QString event = obj.value( kEvent ).toString();
    if( event == "Template" ) qDebug() << __LINE__;
    else if( event == QString::fromUtf8( Protocol::Events::Join ) )             receiveJoin( obj );
    else if( event == QString::fromUtf8( Protocol::Events::Left ) )             receiveLeft( obj );
    else if( event == QString::fromUtf8( Protocol::Events::ID ) )               receiveID( obj );
    else if( event == QString::fromUtf8( Protocol::Events::Operator ) )         receiveOperator( obj );
    else if( event == QString::fromUtf8( Protocol::Events::TransferOperator ) ||
             event == QString::fromUtf8( Protocol::Events::Chat ) ||
             event == QString::fromUtf8( Protocol::Events::ShareView ) )        receiveCommunication( event, obj );
    else if( event == QString::fromUtf8( Protocol::Events::SharePoint ) )       receiveSharePoint( obj );
    else if( event == QString::fromUtf8( Protocol::Events::Initialize ) )
    {
        const QString requestIdKey = QString::fromUtf8( Protocol::Key::RequestId );
        const QString requestId = obj.value( requestIdKey ).toString();
        const bool matchesPending = !m_pending_initialize.isEmpty() &&
            ( requestId == m_pending_initialize.value( requestIdKey ).toString() ||
              ( requestId.isEmpty() && m_mcp_initialize_request_id.isEmpty() ) );
        const bool isMCPResponse = matchesPending && !m_mcp_initialize_request_id.isEmpty();
        const QString status = obj.value(
            QString::fromUtf8( Protocol::Key::Status ) ).toString();
        const QString message = obj.value(
            QString::fromUtf8( Protocol::Key::Message ) ).toString();
        if( isMCPResponse && status != QStringLiteral( "ReadyVolume" ) )
        {
            m_pending_initialize = QJsonObject{};
            setSettingsEnabled( !m_initialized );
            QString error = message.isEmpty() ? QStringLiteral( "The server did not initialize the volume." ) : message;
            if( status == QString::fromUtf8( Protocol::NetcdfStatus::NeedsCamConnectivity ) )
                error += QStringLiteral( " Retry initialize with cam_connectivity_file_path." );
            else if( status == QString::fromUtf8( Protocol::NetcdfStatus::NeedsSlacModes ) )
                error += QStringLiteral( " Retry initialize with slac_mode_file_pattern." );
            emit updateStatusBarMessage( error );
            finishMCPInitialization( {}, "initialization_failed", error );
            return;
        }
        if( !matchesPending && !status.isEmpty() && status != QStringLiteral( "ReadyVolume" ) ) return;
        if ( status == QStringLiteral( "NeedsCamConnectivity" ) )
        {
            showNetcdfAuxiliaryDialog(
                NetcdfAuxiliaryFileDialog::Kind::CamConnectivity, message );
            return;
        }
        if ( status == QStringLiteral( "NeedsSlacModes" ) )
        {
            showNetcdfAuxiliaryDialog(
                NetcdfAuxiliaryFileDialog::Kind::SlacModes, message );
            return;
        }
        if ( status == QStringLiteral( "Error" ) )
        {
            if ( m_netcdf_auxiliary_dialog ) m_netcdf_auxiliary_dialog->setError( message );
            else
            {
                m_pending_initialize = QJsonObject{};
                setSettingsEnabled( true );
                emit updateStatusBarMessage( message );
            }
            return;
        }
        if ( status == QStringLiteral( "SurfaceOnly" ) ||
             status == QStringLiteral( "Unsupported" ) )
        {
            if ( m_netcdf_auxiliary_dialog ) m_netcdf_auxiliary_dialog->close();
            m_pending_initialize = QJsonObject{};
            setSettingsEnabled( true );
            emit updateStatusBarMessage( message );
            return;
        }
        if ( !status.isEmpty() && status != QStringLiteral( "ReadyVolume" ) ) return;
        QString pointObjectUuid;
        m_initialization_settings.clear();
        if( matchesPending )
        {
            const auto mode = static_cast<Viz::Mode>( m_pending_initialize.value( QString::fromUtf8( Protocol::Key::VizMode ) ).toInt() );
            const auto sampling = static_cast<SamplingType>( m_pending_initialize.value( QString::fromUtf8( Protocol::Key::SamplingType ) ).toInt() );
            const auto volume = m_pending_initialize.value( QString::fromUtf8( Protocol::Key::VolumeDataFilePath ) ).toString();
            const auto transfer = m_pending_initialize.value( QString::fromUtf8( Protocol::Key::TransferFunctionFilePath ) ).toString();
            QString modeName;
            switch( mode )
            {
            case Viz::Mode::RemoteClientAndServer: modeName = QStringLiteral( "CS" ); break;
            case Viz::Mode::RemoteInSitu: modeName = QStringLiteral( "IS" ); break;
            case Viz::Mode::LocalClientAndServer: modeName = QStringLiteral( "LocalCS" ); break;
            case Viz::Mode::Local: break;
            }
            QString samplingName;
            switch( sampling )
            {
            case SamplingType::Uniform: samplingName = QStringLiteral( "Uniform" ); break;
            case SamplingType::Metropolis: samplingName = QStringLiteral( "Metropolis" ); break;
            case SamplingType::Rejection: samplingName = QStringLiteral( "Rejection" ); break;
            }
            if( !modeName.isEmpty() && !samplingName.isEmpty() )
            {
                m_initialization_settings = {
                    { QString::fromUtf8( Protocol::Key::McpMode ), modeName },
                    { QString::fromUtf8( Protocol::Key::McpSamplingType ), samplingName },
                    { QString::fromUtf8( Protocol::Key::McpVolumeDataFilePath ), volume },
                    { QString::fromUtf8( Protocol::Key::McpTransferFunctionFilePath ), transfer.isEmpty() ? QVariant{} : QVariant( transfer ) }
                };
            }
            const auto uuids = m_pending_initialize.value( QString::fromUtf8( Protocol::Key::UUID ) ).toArray();
            pointObjectUuid = uuids.at( 0 ).toString();
            if ( m_netcdf_auxiliary_dialog ) m_netcdf_auxiliary_dialog->close();
            m_pending_initialize = QJsonObject{};
        }
        m_initialized = true;
        m_supports_glyph_refresh =
            obj.value( QString::fromUtf8( Protocol::Key::GlyphRefreshProtocolVersion ) ).toInt() ==
            Protocol::GlyphRefresh::Version;
        setSettingsEnabled( false );

        const QString kGlyphParameter            = QString::fromUtf8( Protocol::Key::GlyphParameter );
        const QString kPlotOverLineParameter     = QString::fromUtf8( Protocol::Key::PlotOverLineParameter );
        const QString kPlotOverTimeParameter     = QString::fromUtf8( Protocol::Key::PlotOverTimeParameter );
        const QString kTransferFunctionParameter = QString::fromUtf8( Protocol::Key::TransferFunctionParameter );
        const QString kRepeatLevel               = QString::fromUtf8( Protocol::Key::RepeatLevel );
        // 初期値が欠けている場合も前のデータセットの設定を無効にする。
        emit receiveGlyphParameter( obj.value( kGlyphParameter ).toObject(), true );
        // 初期設定が欠けている場合も、前回の確定状態を引き継がないように通知する。
        emit receivePlotOverLineParameter( obj.value( kPlotOverLineParameter ).toObject(), true );
        if( obj.contains( kPlotOverTimeParameter )     && obj.value( kPlotOverTimeParameter ).isObject() )
        {
            const QJsonObject plotOverTimeParameter = obj.value( kPlotOverTimeParameter ).toObject();
            emit receivePlotOverTimeParameter( plotOverTimeParameter );
        }
        if( obj.contains( kTransferFunctionParameter ) && obj.value( kTransferFunctionParameter ).isObject() )
        {
            const QJsonObject transferFunctionParameter = obj.value( kTransferFunctionParameter ).toObject();
            emit receiveTransferFunctionParameter( transferFunctionParameter );
        }
        if( obj.contains( kRepeatLevel ) && obj.value( kRepeatLevel ).isDouble() )
        {
            QJsonObject repetitionLevelParameter;
            repetitionLevelParameter.insert( kRepeatLevel, obj.value( kRepeatLevel ) );
            emit receiveRepetitionLevelParameter( repetitionLevelParameter );
        }
        if( isMCPResponse ) finishMCPInitialization( pointObjectUuid, {}, {} );
    }
    else if( event == QString::fromUtf8( Protocol::Events::RequestDataAt ) )
    {
        const auto requestId = obj.value( QString::fromUtf8( Protocol::Key::RequestId ) );
        if( !requestId.isUndefined() )
        {
            const auto status = obj.value( QString::fromUtf8( Protocol::Key::Status ) );
            if( requestId.isString() && status.isBool() && !status.toBool() )
                emit glyphRefreshFailed( requestId.toString(), obj.value( QString::fromUtf8( Protocol::Key::Message ) ).toString() );
            return;
        }
        const QString kPlotOverLineParameter     = QString::fromUtf8( Protocol::Key::PlotOverLineParameter );
        const QString kPlotOverTimeParameter     = QString::fromUtf8( Protocol::Key::PlotOverTimeParameter );
        const QString kTransferFunctionParameter = QString::fromUtf8( Protocol::Key::TransferFunctionParameter );
        const QString kEnsembleTransferFunctionParameter = QString::fromUtf8( Protocol::Key::EnsembleTransferFunctionParameter );
        if( obj.contains( kPlotOverLineParameter ) && obj.value( kPlotOverLineParameter ).isObject() )
        {
            const QJsonObject plotOverLineParameter = obj.value( kPlotOverLineParameter ).toObject();
            emit receivePlotOverLineParameter( plotOverLineParameter, false );
        }
        if( obj.contains( kPlotOverTimeParameter ) && obj.value( kPlotOverTimeParameter ).isObject() )
        {
            const QJsonObject plotOverTimeParameter = obj.value( kPlotOverTimeParameter ).toObject();
            emit receivePlotOverTimeParameter( plotOverTimeParameter );
        }
        if( obj.contains( kTransferFunctionParameter ) && obj.value( kTransferFunctionParameter ).isObject() )
        {
            const QJsonObject transferFunctionParameter = obj.value( kTransferFunctionParameter ).toObject();
            emit receiveRequestDataAtTransferFunctionParameter( transferFunctionParameter );
        }
        if( obj.contains( kEnsembleTransferFunctionParameter ) && obj.value( kEnsembleTransferFunctionParameter ).isObject() )
        {
            const QJsonObject ensembleStatisticsParameter = obj.value( kEnsembleTransferFunctionParameter ).toObject();
            emit receiveRequestDataAtEnsembleStatisticsParameter( ensembleStatisticsParameter );
        }
    }
    else if( event == QString::fromUtf8( Protocol::Events::TimeStepControlParameter ) )  emit receiveTimeStepControlParameter( obj );
    else if( event == QString::fromUtf8( Protocol::Events::GlyphParameter ) )            emit receiveGlyphParameter( obj, false );
    else if( event == QString::fromUtf8( Protocol::Events::ObjectInfoParameter ) )       emit receiveObjectInfoParameter( obj );
    else if( event == QString::fromUtf8( Protocol::Events::PlotOverLineParameter ) )     emit receivePlotOverLineParameter( obj, false );
    else if( event == QString::fromUtf8( Protocol::Events::PlotOverTimeParameter ) )     emit receivePlotOverTimeParameter( obj );
    else if( event == QString::fromUtf8( Protocol::Events::TransferFunctionParameter ) ) emit receiveTransferFunctionParameter( obj );
    else if( event == QString::fromUtf8( Protocol::Events::EnsembleStatisticsParameter ) ) emit receiveEnsembleStatisticsParameter( obj );
    else if( event == QString::fromUtf8( Protocol::Events::RepetitionLevelParameter ) )  emit receiveRepetitionLevelParameter( obj );
    else if( event == QString::fromUtf8( Protocol::Events::SelectedFile ) )              emit receiveSelectedFile( obj );
    else if( event == QString::fromUtf8( Protocol::Events::ObjectDelete ) )              emit receiveObjectDelete( obj );
    else if( event == QString::fromUtf8( Protocol::Events::LatestTimeStep ) )            emit updateObjectLatestTimeStep( obj );
}
