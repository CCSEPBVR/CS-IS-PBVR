#ifndef OBJECTEDITOR_H
#define OBJECTEDITOR_H

#include <unordered_set>

#include <QDockWidget>
#include <QHash>
#include <QJsonObject>
#include <QSet>
#include <QVariantList>
#include <QColorDialog>
#include <QFileDialog>
#include <QTimer>
#include <QVariantMap>

#include <kvs/ParticleBasedRenderer>
#include <kvs/PointExporter>
#include <kvs/StochasticLineRenderer>
#include <kvs/StochasticPolygonRenderer>
#include <kvs/StochasticTexturedPolygonRenderer>
#include "Screen.h"

#include "VizMode.h"
#include "WebSocketPair.h"
#include "Worker.h"

#include "RemoteFileDialog.h"

#include "ClientUtils.h"
#include "../../Shared/JsonKeys.h"
#include "../../Shared/ObjectInfoExtractor.h"

namespace Ui
{
class ObjectEditor;
}

class EnsembleTransferFunctionEditor;

class ObjectEditor : public QDockWidget
{
    Q_OBJECT

public:
    explicit ObjectEditor( kvs::qt::jaea::Screen* screen, WebSocketPair* websockets, Viz::Mode* vizMode, QWidget *parent = nullptr );
    ~ObjectEditor();
    void reset();
    // 破棄済みデータを含め、応答を消化するまで新しい要求を待たせる。
    bool hasInFlightDataRequest() const { return m_pending_request_time_step >= 0; }
    bool requestGlyphSameTimeStepReplace();
    void cancelGlyphRefresh( const QString& requestId );
    void setEnsembleTransferFunctionEditor( EnsembleTransferFunctionEditor* editor );
    // Value-only snapshot of registered dataset metadata and live scene objects.
    // Must be called on the GUI thread; never imports data or changes state.
    QVariantList mcpObjects() const;
    enum class ObjectLoadResult
    {
        Registered,
        NotRegistered,
        Disabled,
        UnsupportedMode,
        InvalidPath,
        LoadFailed,
        ApplyFailed,
        Pending,
        NotConnected,
        Busy,
        SendFailed
    };
    ObjectLoadResult loadObjectFromMCP( const QString& requestId, const QString& filePath );
    enum class DisplayResult { Applied, NotApplied, Disabled, NotFound, SendFailed };
    DisplayResult setDisplay( const QString& uuid, bool display );
    DisplayResult setKeepInitial( const QString& uuid, bool keepInitial );
    DisplayResult setKeepFinal( const QString& uuid, bool keepFinal );
    DisplayResult setFocus( const QString& uuid, bool focus );
    struct ObjectUpdateResult
    {
        QVariantMap result;
        QString code;
        QString message;
        bool pending = false;
    };
    ObjectUpdateResult deleteObjectFromMCP( const QString& requestId, const QString& uuid );
    using ObjectColorResult = ObjectUpdateResult;
    ObjectColorResult setObjectColorFromMCP( const QString& requestId, const QString& uuid, const kvs::RGBColor& color );
    ObjectUpdateResult setObjectOpacityFromMCP( const QString& requestId, const QString& uuid, double opacity );
    ObjectUpdateResult setParticleLimitFromMCP( const QString& requestId, int particleLimit );
    ObjectUpdateResult setObjectCoordinateFromMCP( const QString& requestId, const QJsonObject& coordinates );
    ObjectUpdateResult setObjectExportFromMCP( bool enabled, const QString& outputDirectory );

signals:
    void updateStatusBarMessage( const QString& message );
    void updateNumberOfVector( const int numberOfVector );
    void updateIsEnsemble( bool isEnsemble );
    void updateTotalTimeStepRange( int min, int max, const bool isSingleObject );
    void updateFocus( kvs::Vec3 resultMinObjectCoords, kvs::Vec3 resultMaxObjectCoords );
    void updateTranslation();
    void shading( kvs::RendererBase* );
    void dataRequestCompleted( const int requestTimeStep );
    void glyphRefreshFinished( const QString& requestId, int timeStep, const QString& code, const QString& message );
    void allDataRemoved();
    void dataRequestDiscarded(); // Finished without applying a current dataset.
    void mcpObjectLoadFinished( const QString& requestId, const QString& code, const QString& message );
    void mcpObjectDeleteFinished( const QString& requestId, const ObjectUpdateResult& response );
    void mcpObjectColorFinished( const QString& requestId, const ObjectColorResult& response );
    void mcpObjectOpacityFinished( const QString& requestId, const ObjectUpdateResult& response );
    void mcpParticleLimitFinished( const QString& requestId, const ObjectUpdateResult& response );
    void mcpObjectCoordinateFinished( const QString& requestId, const ObjectUpdateResult& response );

public slots:
    void onOperatorStateUpdate( const bool operatorState ); // true: 権限有り, false: 権限無し

    // NOTE:バイナリソケット用
    void onUnpack( const QByteArray& binary );
    void onGlyphRefreshData( const QString& requestId, const QByteArray& body );
    void onGlyphRefreshFailed( const QString& requestId, const QString& message );

    // NOTE:テキストソケット用
    void onReceiveObjectInfoParameter( const QJsonObject& payload );

    void onReceiveSelectedFile( const QJsonObject& payload );
    void onReceiveObjectDelete( const QJsonObject& payload );

    void onUpdateObjectLatestTimeStep( const QJsonObject& payload );

    void onGlyphParameterUpdate();
    void onTransferFunctionUpdate();

    void onRequestDataAt( int requestTimeStep );
    void onRequestDataAtWithId( int requestTimeStep, const QString& requestId );

    void onLoadParameter( const QString& filePath ); // KPI
    void onSaveParameter( const QString& filePath ); // KPI

private:
    Ui::ObjectEditor *ui;

    kvs::qt::jaea::Screen* m_screen = nullptr;

    WebSocketPair* m_web_sockets    = nullptr;
    Viz::Mode* m_viz_mode           = nullptr;
    EnsembleTransferFunctionEditor* m_ensemble_transfer_function_editor = nullptr;

    bool m_is_operator              = true;

    QStandardItemModel *m_model     = nullptr;
    QHash<int, int> m_registered_time_steps; // copied at scene registration/replacement

    QList<QWidget*> m_group_common_object_widgets;              // 全オブジェクト共通で表示させるウィジェット群
    QList<QWidget*> m_group_common_server_point_object_widgets; // サーバポイントオブジェクト(ClientServer/In-Situ)で表示させるウィジェット群
    QList<QWidget*> m_group_client_server_point_object_widgets; // サーバポイントオブジェクト(ClientServer)で表示させるウィジェット群
    QList<QWidget*> m_group_nontexture_polygon_object_widgets;  // テクスチャ無しポリゴンオブジェクトで表示させるウィジェット群

    // NOTE:フォーカス対象の最小最大オブジェクトの計算結果格納用変数
    kvs::Vec3 m_result_min_object_coords;
    kvs::Vec3 m_result_max_object_coords;

    QString m_glyph_refresh_request_id;
    int m_pending_request_time_step = -1;
    int m_scene_time_step = -1;
    quint64 m_data_generation = 0;    // GUI-only; invalidated on full removal/reset.
    quint64 m_request_generation = 0; // Dataset generation of the in-flight request.
    quint64 m_request_serial = 0;     // Distinguishes queued callbacks across reset.
    bool m_is_waiting_local_request = false;
    bool m_is_waiting_server_request = false;
    QString m_mcp_object_load_request_id;
    QString m_mcp_object_load_uuid;
    QTimer m_mcp_object_load_timer;
    QString m_mcp_object_delete_request_id;
    QString m_mcp_object_delete_uuid;
    QTimer m_mcp_object_delete_timer;
    QString m_mcp_object_color_request_id;
    QString m_mcp_object_color_uuid;
    kvs::RGBColor m_mcp_object_color;
    bool m_mcp_object_color_superseded = false;
    QTimer m_mcp_object_color_timer;
    QSet<QString> m_server_polygon_colors_to_confirm;
    QString m_mcp_object_opacity_request_id;
    QString m_mcp_object_opacity_uuid;
    double m_mcp_object_opacity = 0.0;
    bool m_mcp_object_opacity_superseded = false;
    QTimer m_mcp_object_opacity_timer;
    QSet<QString> m_server_polygon_opacities_to_confirm;
    QString m_mcp_particle_limit_request_id;
    QString m_mcp_particle_limit_uuid;
    int m_mcp_particle_limit = 0;
    int m_mcp_particle_limit_initial_draft = 0;
    bool m_mcp_particle_limit_superseded = false;
    QTimer m_mcp_particle_limit_timer;
    QString m_mcp_object_coordinate_request_id;
    QJsonObject m_mcp_object_coordinate_patch;
    QJsonObject m_mcp_object_coordinate_initial_draft;
    QSet<QString> m_mcp_object_coordinate_gui_changes;
    QTimer m_mcp_object_coordinate_timer;

    void setWidgetsVisible( const QList<QWidget*>& widgets, const bool visible );
    void updateUI( const QModelIndex& index );

    template<typename F>
    void updateSelectedObjectInfoParameter( F func );

    void addObjectInfoToModel( ObjectInfoExtractor::ObjectInfo& objectInfo, bool applyFocus = true );
    bool addLocalObjectFile( const QString& filePath, bool fromMcp = false );
    ObjectLoadResult loadLocalObjectForMCP( const QString& filePath );
    bool sendSelectedFile( const QString& filePath, const QString& uuid, const QString& requestId = {} );
    void finishMCPObjectLoad( const QString& code = {}, const QString& message = {} );
    int findObjectRow( const QString& uuid ) const;
    QStandardItem* replacementFocusItem( int removedRow, bool applied ) const;
    bool removeObjectRow( int row, bool applyFocus, const QString& sharedFocusUuid = {} );
    bool sendObjectDelete( const QString& uuid, const QString& requestId = {}, const QString& sharedFocusUuid = {} );
    ObjectUpdateResult confirmMCPObjectDelete( const QString& uuid ) const;
    void finishMCPObjectDelete( const ObjectUpdateResult& response );
    ObjectColorResult updateMCPObjectColor( const QString& uuid, const kvs::RGBColor& color, const QString& remoteRequestId = {} );
    void onMCPObjectColorResponse( const QJsonObject& payload );
    void finishMCPObjectColor( const ObjectColorResult& response );
    ObjectUpdateResult updateMCPObjectOpacity( const QString& uuid, double opacity, const QString& remoteRequestId = {} );
    void onMCPObjectOpacityResponse( const QJsonObject& payload );
    void finishMCPObjectOpacity( const ObjectUpdateResult& response );
    QList<QStandardItem*> serverPointObjects() const;
    void onMCPParticleLimitResponse( const QJsonObject& payload );
    void finishMCPParticleLimit( const ObjectUpdateResult& response );
    void onMCPObjectCoordinateResponse( const QJsonObject& payload );
    void finishMCPObjectCoordinate( const ObjectUpdateResult& response );
    bool applyObjectChanges( bool requireServerQueue = false );
    bool sendObjectInfoPatch( const QJsonObject& patch, const QString& requestId = {} );
    bool sendObjectInfoChanges( const QJsonArray& patches, const kvs::Vec3& minCoords, const kvs::Vec3& maxCoords );
    void refreshFocusCoords();
    void refreshLoadedObjectVisibility( const ObjectInfoExtractor::ObjectInfo& info );
    void calculateTotalMinMaxTimeStep();

    bool sendNeedSameTimeStepReplacePatches( const std::function<bool( ObjectInfoExtractor::Format )>& isTargetFormat );

    void updateVisibility( const int requestTimeStep );
    void registerObject( ObjectInfoExtractor::ObjectInfo& info );
    void replaceObject( ObjectInfoExtractor::ObjectInfo& info );
    void replacePolygonRenderer( int rendererId );
    bool applyObjectExport( const QModelIndex& index, const QString& outputDirectory );
    void exportPointObject( const ObjectInfoExtractor::ObjectInfo& info, int requestTimeStep );
    void unpackServerData( const QByteArray& binary );
    void failGlyphRefresh( const QString& requestId, const QString& code, const QString& message );
    void requestServerDataAt( const int requestTimeStep );
    void beginHybridDataRequest( const int requestTimeStep );
    void completeLocalDataRequest( const int requestTimeStep );
    void applyImportedObjects( const QVariantList& results );
    void completeServerDataRequest( const int requestTimeStep );
    void invalidateDataRequests();
    void finishDataRequest();
    void dataRequestComplete(
        const int requestTimeStep,
        const bool notifyCompletion = true,
        const bool processLocalObjects = true,
        const bool processServerObjects = true );

private slots:
    void onSelectionChanged( const QItemSelection &selected, const QItemSelection &deselected );

    // 全オブジェクト共通
    void onFocusCheckBoxToggled( bool checked );

    // サーバポイントオブジェクト(ClientServer/In-Situ共通)
    void onParticleLimitSpinBoxValueChanged( int value );
    void onExtraOpacityFactorDoubleSpinBoxValueChanged( double value );

    // サーバポイントオブジェクト(ClientServerのみ)
    void onCoordinateLineEditTextChanged();
    void onExportButtonClicked();

    // テスクチャ無しポリゴン(.stlのみ) // FIXME:KVSMLPolygonObjectは不透明度のみ操作できるようにしたほうがいいかもしれません。
    void onColorLabelDoubleClicked();
    void onOpacityDoubleSpinBoxValueChanged( double value );

    void onBrowse();
    void onDelete();
    void onApply();
};

#endif // OBJECTEDITOR_H
