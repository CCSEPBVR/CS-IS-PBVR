#include "Communication.h"
#include "ui_Communication.h"

#ifdef Q_OS_LINUX
#include <QColor>
#include <QPalette>
#endif
#include <QDebug>
#include <QHostAddress>
#include <QUrlQuery>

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
        m_is_operator = true;
        emit updateOperatorState( m_is_operator );

        ui->connectPushButton                 ->setEnabled( false );
        ui->disconnectPushButton              ->setEnabled( true );
    }
    else if( m_connection_timer.isActive() )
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
        finishMCPInitialization( {}, "server_disconnected", "The server disconnected during initialization." );
        *m_viz_mode = Viz::Mode::Local;
        m_user_id = -1;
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

    ui->textBrowser->append( QString( "--- User[%1] Join" ).arg( userID ) );
}

void Communication::receiveLeft( const QJsonObject& payload )
{
    const int userID = payload.value( QString::fromUtf8( Protocol::Key::UserID ) ).toInt(); // NOTE:退出者のUserID

    ui->textBrowser->append( QString( "--- User[%1] Left" ).arg( userID ) );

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
    const int userID = payload.value( QString::fromUtf8( Protocol::Key::UserID ) ).toInt(); // NOTE:自分自身のUserID

    m_user_id = userID;
    ui->IDLineEdit->setText( QString::number( userID ) );
    ui->textBrowser->append( QString( "--- Your User ID is [%1]" ).arg( userID ) );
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
    const int oldOperatorID = payload.value( QString::fromUtf8( Protocol::Key::OldOperatorID ) ).toInt(); // NOTE:以前の操作権ユーザのUserID
    const int newOperatorID = payload.value( QString::fromUtf8( Protocol::Key::NewOperatorID ) ).toInt(); // NOTE:新しい操作権ユーザのUserID

    m_is_operator = ( m_user_id == newOperatorID );
    emit updateOperatorState( m_is_operator );

    ui->isOperatorLineEdit->setText( m_is_operator ? "true" : "false" );
    ui->textBrowser->append( QString( "--- Operator change [%1] to [%2]" ).arg( oldOperatorID ).arg( newOperatorID ) );
}

void Communication::receiveChat( const QJsonObject& payload )
{
    const int userID       = payload.value( QString::fromUtf8( Protocol::Key::UserID ) ).toInt();  // NOTE:発言者のUserID
    const QString chatText = payload.value( QString::fromUtf8( Protocol::Key::Text ) ).toString(); // NOTE:チャット内容

    ui->textBrowser->append( QString( "User[%1]: %2" ).arg( userID ).arg( chatText ) );
}

void Communication::receiveShareView( const QJsonObject& payload )
{
    const int userID = payload[QString::fromUtf8( Protocol::Key::UserID )].toInt();
    const QString userIDStr = QString::number( userID );

    QJsonArray matrixArray = payload[QString::fromUtf8( Protocol::Key::Matrix )].toArray();
    kvs::Matrix44f mat;
    for( int row = 0; row < 4; ++row )
    {
        QJsonArray row_array = matrixArray.at( row ).toArray();
        for( int col = 0; col < 4; ++col )
        {
            mat[row][col] = static_cast<float>( row_array.at( col ).toDouble() );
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

    // Role 定義（分かりやすく）
    constexpr int RoleXform  = Qt::UserRole + 1;
    constexpr int RoleUserID = Qt::UserRole + 2;

    // 既存アイテムを UserID で検索
    QStandardItem* target_item = nullptr;
    for( int row = 0; row < m_share_view_list_model->rowCount(); ++row )
    {
        QStandardItem* it = m_share_view_list_model->item( row );
        if( !it ) continue;

        if( it->data( RoleUserID ).toInt() == userID )
        {
            target_item = it;
            break;
        }
    }

    if( target_item )
    {
        target_item->setText( label );
        target_item->setData( QVariant::fromValue( recieveXform ), RoleXform );
        target_item->setData( userID, RoleUserID );
    }
    else
    {
        QStandardItem* item = new QStandardItem( label );
        item->setData( QVariant::fromValue( recieveXform ), RoleXform );
        item->setData( userID, RoleUserID );
        item->setFlags( item->flags() & ~Qt::ItemIsEditable );
        m_share_view_list_model->appendRow( item );
    }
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
    if( !m_web_sockets->isConnected() )
    {
        emit updateStatusBarMessage( k_not_connected_text );
        return;
    }

    if( !m_is_operator )
    {
        emit updateStatusBarMessage( "You are not the operator." );
        return;
    }

    bool isValid = false;
    int targetID = ui->transferOperatorIDlineEdit->text().toInt( &isValid );

    if( !isValid )
    {
        emit updateStatusBarMessage( "Invalid ID." );
        return;
    }

    if( m_user_id == targetID )
    {
        emit updateStatusBarMessage( "You cannot transfer yourself." );
    }

    m_web_sockets->text()->sendTextMessage( QJsonDocument( {
                                                          { QString::fromUtf8( Protocol::Key::Event )   , QString::fromUtf8( Protocol::Events::TransferOperator )},
                                                          { QString::fromUtf8( Protocol::Key::TargetID ), targetID },
                                                          } ).toJson( QJsonDocument::Compact ) );
}

void Communication::onSendChatMessage()
{
    if( !m_web_sockets->isConnected() )
    {
        emit updateStatusBarMessage( k_not_connected_text );
        return;
    }

    QString text = ui->chatLineEdit->text().trimmed();
    if( text.isEmpty() ) return;

    m_web_sockets->text()->sendTextMessage( QJsonDocument( {
                                                          { QString::fromUtf8( Protocol::Key::Event ), QString::fromUtf8( Protocol::Events::Chat ) },
                                                          { QString::fromUtf8( Protocol::Key::Text ) , text },
                                                          } ).toJson( QJsonDocument::Compact ) );
    ui->chatLineEdit->clear();
}

void Communication::onItemDoubleClicked(const QModelIndex& index)
{
    if( !index.isValid() ) return;

    QVariant data = index.data( Qt::UserRole + 1 );
    if( data.canConvert<kvs::Xform>() )
    {
        m_screen->reset();
        kvs::Xform xform = data.value<kvs::Xform>();
        m_screen->scene()->objectManager()->rotate( xform.rotation() );
        m_screen->scene()->objectManager()->translate( xform.translation() );
        m_screen->scene()->objectManager()->scale( xform.scaling() );
    }
    m_screen->update();
}

void Communication::onShareView()
{
    if( !m_web_sockets->isConnected() )
    {
        emit updateStatusBarMessage( k_not_connected_text );
        return;
    }

    kvs::Xform currentXform     = m_screen->scene()->objectManager()->xform();
    const kvs::Matrix44f matrix = currentXform.toMatrix();

    QJsonArray matrixArray;
    for( int row = 0; row < 4; ++row )
    {
        QJsonArray rowArray;
        for( int col = 0; col < 4; ++col )
        {
            rowArray.append( matrix[row][col] );
        }
        matrixArray.append( rowArray );
    }

    m_web_sockets->text()->sendTextMessage( QJsonDocument( {
                                                          { QString::fromUtf8( Protocol::Key::Event ) , QString::fromUtf8( Protocol::Events::ShareView ) },
                                                          { QString::fromUtf8( Protocol::Key::Matrix ), matrixArray },
                                                          } ).toJson( QJsonDocument::Compact ) );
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
    else if( event == QString::fromUtf8( Protocol::Events::TransferOperator ) ) receiveTransferOperator( obj );
    else if( event == QString::fromUtf8( Protocol::Events::Chat ) )             receiveChat( obj );
    else if( event == QString::fromUtf8( Protocol::Events::ShareView ) )        receiveShareView( obj );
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
        if( matchesPending )
        {
            const auto uuids = m_pending_initialize.value( QString::fromUtf8( Protocol::Key::UUID ) ).toArray();
            pointObjectUuid = uuids.at( 0 ).toString();
            if ( m_netcdf_auxiliary_dialog ) m_netcdf_auxiliary_dialog->close();
            m_pending_initialize = QJsonObject{};
        }
        m_initialized = true;
        setSettingsEnabled( false );

        const QString kGlyphParameter            = QString::fromUtf8( Protocol::Key::GlyphParameter );
        const QString kPlotOverLineParameter     = QString::fromUtf8( Protocol::Key::PlotOverLineParameter );
        const QString kPlotOverTimeParameter     = QString::fromUtf8( Protocol::Key::PlotOverTimeParameter );
        const QString kTransferFunctionParameter = QString::fromUtf8( Protocol::Key::TransferFunctionParameter );
        const QString kRepeatLevel               = QString::fromUtf8( Protocol::Key::RepeatLevel );
        if( obj.contains( kGlyphParameter ) && obj.value( kGlyphParameter ).isObject() )
        {
            const QJsonObject glyphParameter = obj.value( kGlyphParameter ).toObject();
            emit receiveGlyphParameter( glyphParameter );
        }
        if( obj.contains( kPlotOverLineParameter )     && obj.value( kPlotOverLineParameter ).isObject() )
        {
            const QJsonObject plotOverLineParameter = obj.value( kPlotOverLineParameter ).toObject();
            emit receivePlotOverLineParameter( plotOverLineParameter );
        }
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
        const QString kPlotOverLineParameter     = QString::fromUtf8( Protocol::Key::PlotOverLineParameter );
        const QString kPlotOverTimeParameter     = QString::fromUtf8( Protocol::Key::PlotOverTimeParameter );
        const QString kTransferFunctionParameter = QString::fromUtf8( Protocol::Key::TransferFunctionParameter );
        const QString kEnsembleTransferFunctionParameter = QString::fromUtf8( Protocol::Key::EnsembleTransferFunctionParameter );
        if( obj.contains( kPlotOverLineParameter ) && obj.value( kPlotOverLineParameter ).isObject() )
        {
            const QJsonObject plotOverLineParameter = obj.value( kPlotOverLineParameter ).toObject();
            emit receivePlotOverLineParameter( plotOverLineParameter );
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
    else if( event == QString::fromUtf8( Protocol::Events::GlyphParameter ) )            emit receiveGlyphParameter( obj );
    else if( event == QString::fromUtf8( Protocol::Events::ObjectInfoParameter ) )       emit receiveObjectInfoParameter( obj );
    else if( event == QString::fromUtf8( Protocol::Events::PlotOverLineParameter ) )     emit receivePlotOverLineParameter( obj );
    else if( event == QString::fromUtf8( Protocol::Events::PlotOverTimeParameter ) )     emit receivePlotOverTimeParameter( obj );
    else if( event == QString::fromUtf8( Protocol::Events::TransferFunctionParameter ) ) emit receiveTransferFunctionParameter( obj );
    else if( event == QString::fromUtf8( Protocol::Events::EnsembleStatisticsParameter ) ) emit receiveEnsembleStatisticsParameter( obj );
    else if( event == QString::fromUtf8( Protocol::Events::RepetitionLevelParameter ) )  emit receiveRepetitionLevelParameter( obj );
    else if( event == QString::fromUtf8( Protocol::Events::SelectedFile ) )              emit receiveSelectedFile( obj );
    else if( event == QString::fromUtf8( Protocol::Events::ObjectDelete ) )              emit receiveObjectDelete( obj );
    else if( event == QString::fromUtf8( Protocol::Events::LatestTimeStep ) )            emit updateObjectLatestTimeStep( obj );
}
