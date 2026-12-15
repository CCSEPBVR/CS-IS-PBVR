#ifndef COMMUNICATION_H
#define COMMUNICATION_H

#include <QDockWidget>
#include <QFileDialog>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariantMap>
#include <optional>

#include <kvs/StochasticPolygonRenderer>
#include "Screen.h" // <kvs/qt/Screen>

#include "VizMode.h"
#include "WebSocketPair.h"

#include "ClientUtils.h"
#include "NetcdfAuxiliaryFileDialog.h"

#include "../../Shared/JsonKeys.h"
#include "../../Shared/ObjectInfoExtractor.h"

namespace Ui
{
class Communication;
}

class Communication : public QDockWidget
{
    Q_OBJECT

public:
    enum SamplingType
    {
        Uniform    = 0,
        Metropolis = 1,
        Rejection  = 2,
    };

    enum class ApplyShareViewResult { Applied, NotFound, Failed };

    // CS の Glyph 更新に要求 ID 付き応答が利用できるかを返す。
    bool supportsGlyphRefresh() const { return m_supports_glyph_refresh; }
    explicit Communication( kvs::qt::jaea::Screen* screen, WebSocketPair* webSockets, Viz::Mode* vizMode, QWidget *parent = nullptr );
    ~Communication();

    void connectToServer( const QString& ipAddress = {} );
    void disconnectFromServer();
    void initializeFromMCP( const QString& requestId, std::optional<Viz::Mode> requestedMode,
                            std::optional<SamplingType> requestedSamplingType,
                            const QString& requestedVolumePath, const QString& requestedTransferFunctionPath,
                            const QString& camConnectivityPath = {}, const QString& slacModePattern = {} );
    void transferOperator( int targetID, const QString& requestId = {} );
    bool sendChat( const QString& text, const QString& requestId = {} );
    void shareView( const QString& requestId = {} );
    ApplyShareViewResult applyShareView( int userID );
    QVariantMap connectionState() const;
    QVariantMap userState() const;
    QStringList chatLog() const;
    QVariantList shareList() const;

signals:
    void updateStatusBarMessage( const QString& message );
    void updateServerState( const bool serverState );     // true: 接続中 , false: 未接続
    void updateOperatorState( const bool operatorState ); // true: 権限有り, false: 権限無し
    void textMessageSent( const QString& message );
    void serverConnectionFinished( bool connected, const QString& code, const QString& message );
    void serverDisconnectionFinished( const QString& code, const QString& message );
    void mcpInitializationFinished( const QString& requestId, const QString& pointObjectUuid,
                                    const QString& code, const QString& message );
    void mcpCommunicationFinished( const QString& requestId, const QVariantMap& result,
                                   const QString& code, const QString& message );

    // NOTE:バイナリソケット用
    void unpack( const QByteArray& binary );
    void glyphRefreshData( const QString& requestId, const QByteArray& body );
    void glyphRefreshFailed( const QString& requestId, const QString& message );

    // NOTE:テキストソケット用
    void receiveTimeStepControlParameter ( const QJsonObject& payload );
    void receiveGlyphParameter           ( const QJsonObject& payload, bool isInitialization );
    void receiveObjectInfoParameter      ( const QJsonObject& payload );
    void receivePlotOverLineParameter    ( const QJsonObject& payload, bool isInitialization );
    void receivePlotOverTimeParameter    ( const QJsonObject& payload );
    void receiveTransferFunctionParameter( const QJsonObject& payload );
    void receiveEnsembleStatisticsParameter( const QJsonObject& payload );
    void receiveRepetitionLevelParameter ( const QJsonObject& payload );

    // NOTE:時系列更新用
    void receiveRequestDataAtTransferFunctionParameter( const QJsonObject& payload );
    void receiveRequestDataAtEnsembleStatisticsParameter( const QJsonObject& payload );

    void receiveSelectedFile( const QJsonObject& payload );
    void receiveObjectDelete( const QJsonObject& payload );

    // NOTE:In-Situ用オブジェクトのタイムステップが更新されたときの受信
    void updateObjectLatestTimeStep( const QJsonObject& payload );

public slots:
    void onUpdateFocus( kvs::Vec3 resultMinObjectCoords, kvs::Vec3 resultMaxObjectCoords );

    void onToggleShowHideSharePoint();
    void onDrawVRSharePoint( kvs::Real32 CoordArray[ 2 * 3 ], kvs::Real32 DirectionArray[ 2 * 3 ] );
    void onLoadParameter( const QString& filePath ); // KPI
    void onSaveParameter( const QString& filePath ); // KPI

private:
    static constexpr const char* k_not_connected_text = "Not connected.";
    static constexpr int k_connection_timeout_ms = 15000;
    static constexpr int k_disconnection_timeout_ms = 15000;
    static constexpr int k_mcp_initialization_timeout_ms = 110000;
    static constexpr int k_mcp_communication_timeout_ms = 15000;

    // Role 定義（分かりやすく）
    enum ShareViewRole { RoleXform = Qt::UserRole + 1, RoleUserID };

    Ui::Communication *ui;

    kvs::qt::jaea::Screen* m_screen = nullptr;

    WebSocketPair* m_web_sockets    = nullptr;
    Viz::Mode* m_viz_mode           = nullptr;

    QString m_user_uuid;
    QUrl m_connection_address;
    QTimer m_connection_timer;
    QTimer m_disconnection_timer;
    int m_user_id                   = -1;
    int m_operator_id               = -1;
    bool m_is_operator              = true;
    QSet<int> m_logged_in_user_ids;
    QStringList m_chat_log;

    kvs::PolygonObject* m_share_polygon_object = nullptr;

    std::map<int, bool> m_shared_users;

    QStandardItemModel* m_share_view_list_model = nullptr;
    QJsonObject m_pending_initialize;
    QVariantMap m_initialization_settings;
    QString m_mcp_initialize_request_id;
    QTimer m_mcp_initialization_timer;
    QString m_mcp_communication_request_id;
    QJsonObject m_mcp_communication_request;
    QTimer m_mcp_communication_timer;
    bool m_initialized = false;
    bool m_supports_glyph_refresh = false;
    NetcdfAuxiliaryFileDialog* m_netcdf_auxiliary_dialog = nullptr;

    void webSocketConnected();
    void webSocketDisconnected();
    void finishServerConnection( bool connected, const QString& message );
    void scheduleConnectionFailure( const QString& message );

    void updateVizMode();
    void setSettingsEnabled( bool enabled );
    SamplingType selectedSamplingType() const;
    void startInitialize( Viz::Mode mode, SamplingType samplingType,
                          const QString& volumePath, const QString& transferFunctionPath,
                          const QString& camConnectivityPath = {}, const QString& slacModePattern = {} );
    void finishMCPInitialization( const QString& pointObjectUuid, const QString& code,
                                  const QString& message );
    void sendPendingInitialize();
    void showNetcdfAuxiliaryDialog( NetcdfAuxiliaryFileDialog::Kind kind,
                                    const QString& error = QString() );
    bool checkCommunicationConnection( const QString& requestId );
    bool sendCommunication( QJsonObject payload, const QString& requestId );
    void reportCommunicationError( const QString& requestId, const QString& code, const QString& message );
    void receiveCommunication( const QString& event, const QJsonObject& payload );
    void finishMCPCommunication( const QVariantMap& result, const QString& code = {}, const QString& message = {} );
    void appendChatLog( const QString& entry );
    QStandardItem* shareViewItem( int userID ) const;
    bool applyShareView( const QModelIndex& index );

    // NOTE:テキストソケット用
    // NOTE:メッセージ受信時Communicationクラスが処理を担当する部分
    void receiveJoin            ( const QJsonObject& payload );
    void receiveLeft            ( const QJsonObject& payload );
    void receiveID              ( const QJsonObject& payload );
    void receiveOperator        ( const QJsonObject& payload );
    void receiveTransferOperator( const QJsonObject& payload );
    void receiveChat            ( const QJsonObject& payload );
    QStandardItem* receiveShareView( const QJsonObject& payload );
    void receiveSharePoint      ( const QJsonObject& payload );

private slots:
    void onConnectClicked();
    void onDisconnectClicked();

    void onModeClicked();
    void onVolumeDataFilePathClicked();
    void onTransferFunctionFilePathClicked();
    void onSettingsApplyClicked();

    void onTransferOperator();
    void onSendChatMessage();
    void onItemDoubleClicked( const QModelIndex& index );
    void onShareView();

    void onBinaryWebSocketConnected();
    void onBinaryWebSocketDisconnected();
    void onBinaryWebSocketMessageReceived( const QByteArray& binary );
    void onTextWebSocketConnected();
    void onTextWebSocketDisconnected();
    void onTextWebSocketMessageReceived( const QString& receivedMessage );
    void onGlyphRefreshFrame( const QByteArray& frame );
};

#endif // COMMUNICATION_H
