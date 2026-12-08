#ifndef SERVER_H
#define SERVER_H

#include <locale>
#include <codecvt>
#include <thread>
#include <atomic>
#include <string>

#ifdef _WIN32
#include <uwebsockets/App.h>
#else
#include <App.h>
#endif

#include "Worker.h"
#include "ServerUtils.h"

#include "Worker.h"
#include "ServerUtils.h"

#include <vismodule/ParticleProperty>
#include <vismodule/GlyphProperty>
#include <vismodule/PlotOverLineProperty>
#include <vismodule/PlotOverTimeProperty>

#include "../../Shared/json.hpp"
#include "../../Shared/JsonKeys.h"
#include "../../Shared/ObjectInfoExtractor.h"

constexpr bool SSL = false;

struct ClientState;

struct PerSocket
{
    std::shared_ptr<ClientState> state;
};

struct ClientState
{
    std::string userUUID;
    int userID = -1;
    bool isOperator = false;
    bool pot_snapshot_pending = false;
    std::string pot_apply_id;
    uWS::WebSocket<false, true, PerSocket>* binary_ws = nullptr;
    uWS::WebSocket<false, true, PerSocket>* text_ws = nullptr;
};

class Server
{
public:
    enum class SocketType { Binary, Text };

    enum SamplingType
    {
        Uniform    = 0,
        Metropolis = 1,
        Rejection  = 2,
    };

    Server( int port );
    ~Server();

private:
    static constexpr std::string_view k_binary_topic = "BINARY";
    static constexpr std::string_view k_text_topic = "TEXT";

    int m_port;
    uWS::App m_u_web_sockets;
    std::unordered_map<std::string, std::shared_ptr<ClientState>> m_clients;
    int m_next_user_id = 0;

    int m_mpi_size;
    int m_mpi_rank;

    ServerMode m_server_mode;

    GlyphProperty* m_glyph_property;
    MultiVolumePropertyList* m_multi_volume_property_list;
    ParticleProperty* m_particle_property;
    PlotOverLineProperty* m_pol_property;
    PlotOverTimeProperty* m_pot_property;
    std::vector<ObjectInfoExtractor::ObjectInfo>* m_objects;
    std::string m_current_ensemble_statistic = "mean";

    std::atomic<bool> m_last_step_monitor_is_running;     // LAST_STEPを監視するスレッドに終了信号を送る変数
    std::thread m_last_step_monitor_thread;               // state.txtのLAST_STEPを監視するスレッド
    std::atomic<bool> m_plot_over_time_sender_is_running; // Plot Over Timeをクライアントに送信するスレッドに終了信号を送る変数
    std::thread m_plot_over_time_sender_thread;           // Plot Over Timeをクライアントに送信するスレッド

    // Only one CS observation is retained. Applied settings live in m_pot_property.
    std::string m_pot_dataset_id;
    nlohmann::json m_pot_observation;
    nlohmann::json m_pot_samples = nlohmann::json::array();
    std::string m_pot_state = "idle";
    nlohmann::json appliedPOTObservation() const;
    nlohmann::json potSnapshot() const;
    void generatePOTCS();
    void sendPOTMessage( const nlohmann::json& message );
    void flushPOTSnapshot( uWS::WebSocket<false, true, PerSocket>* ws );
    void dispatchMessage( uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received );

    void reset();
    void onUpgrade(uWS::HttpResponse<SSL>* res, uWS::HttpRequest* req, struct us_socket_context_t* context, SocketType type);
    void onOpen(uWS::WebSocket<false, true, PerSocket>* ws, SocketType socketType);
    void onMessage(uWS::WebSocket<false, true, PerSocket>* ws, std::string_view msg, uWS::OpCode);
    void onClose(uWS::WebSocket<false, true, PerSocket>* ws, int /*code*/, std::string_view /*msg*/);

    void transferOperator(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received);
    void chat(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received);
    void shareView(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received);
    void sharePoint(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received);
    void initialize(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received);
    void requestDataAt(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received);
    void receiveTimeStepControlParameter(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received);
    void receiveGlyphParameter(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received);
    void receiveObjectInfoParameter(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received);
    void receiveObjectInfoUpdateRequest(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received);
    void refreshObjectParticleParameters(ParticleProperty& particleProperty);
    void receiveServerSideSameTimeStepReplace(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received);
    void receivePlotOverLineParameter(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received);
    void receivePlotOverTimeParameter(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received);
    void receiveTransferFunctionParameter(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received);
    void receiveEnsembleStatisticsParameter(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received);
    void receiveRepetitionLevelParameter(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received);
    void fileList(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received);
    void selectedFile(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received);
    void receiveObjectDelete(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received);

    bool assignOperator(int oldOperatorID, int newOperatorID,
                        uWS::WebSocket<false, true, PerSocket>* sender = nullptr,
                        const nlohmann::json& requestId = nullptr);
    void publishCommunication(const nlohmann::json& message,
                              uWS::WebSocket<false, true, PerSocket>* sender,
                              const nlohmann::json& requestId);
    std::vector<char> pack(const int timeStep);
    std::size_t calculateTotalSize() const;
    void LastStepMonitorLoop();
    void PlotOverTimeSenderLoop();
};

#endif // SERVER_H
