#include "Server.h"
#include "../../Shared/GlyphRefreshWire.h"
#include <cstdint>

#include "../../Shared/TransferFunction.h"
#include "../Utils/ObjectInfoUtils.h"
#include <filesystem>
#include <chrono>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <optional>
#include <algorithm>
#include <regex>
#include <cmath>
#include <limits>
#include <iterator>

#ifndef CPU_VER
#include "mpi.h"
#endif

#ifdef EXTEND_FILE_FORMAT
#include <kvs/extendedfileformat/Netcdf>
#endif

#include <vismodule/KVSMLObjectPlotOverLine>
#include <vismodule/InitialStep>
#include <vismodule/GenerateParticle>
#include <vismodule/GeneratePOL>
#include <vismodule/GeneratePOT>
#include <vismodule/ParticleMonitor>
#include <vismodule/ParameterFileReader>
#include <vismodule/ParameterFileWriter>

namespace
{
// 初期化通知と Apply 応答に使用する Glyph 設定の全項目を作成する。
nlohmann::json glyphSnapshot(const GlyphProperty& settings)
{
    nlohmann::json glyphParameter;

    glyphParameter[Protocol::Key::Type] = settings.m_glyph_type;
    glyphParameter[Protocol::Key::ScaleFactor] = settings.m_scale_factor;

    glyphParameter[Protocol::Key::Direction1] = toVariableIndex(settings.m_direction_variable[0]);
    glyphParameter[Protocol::Key::Direction2] = toVariableIndex(settings.m_direction_variable[1]);
    glyphParameter[Protocol::Key::Direction3] = toVariableIndex(settings.m_direction_variable[2]);

    glyphParameter[Protocol::Key::SizeMode] = settings.m_size_sampling_method;
    {
        nlohmann::json sizeVarArray = nlohmann::json::array();
        for (const auto& var : settings.m_size_variable)
        {
            sizeVarArray.push_back(toVariableIndex(var));
        }
        glyphParameter[Protocol::Key::SizeVariables] = std::move(sizeVarArray);
    }

    glyphParameter[Protocol::Key::DistributionMode] = settings.m_distribution_mode;
    glyphParameter[Protocol::Key::NumberOfSamplePoints] = settings.m_number_of_sampling_point;
    glyphParameter[Protocol::Key::Seed] = settings.m_seed;
    glyphParameter[Protocol::Key::Stride] = settings.m_stride;

    glyphParameter[Protocol::Key::ColorMap] = settings.m_glyph_color_map_table;
    glyphParameter[Protocol::Key::ColorDataMode] = settings.m_color_data_sampling_method;

    {
        nlohmann::json colorVarArray = nlohmann::json::array();
        for (const auto& var : settings.m_color_data_variable)
        {
            colorVarArray.push_back(toVariableIndex(var));
        }
        glyphParameter[Protocol::Key::ColorDataVariables] = std::move(colorVarArray);
    }

    return glyphParameter;
}

std::string EnvValueOrUnset( const char* name )
{
    const char* value = std::getenv( name );
    return value ? std::string( value ) : std::string( "(unset)" );
}

std::vector<std::string> ExpandNumericWildcard( const std::string& wildcard,
                                                std::string& error )
{
    error.clear();
    const std::filesystem::path path( wildcard );
    const auto directory = path.has_parent_path() ? path.parent_path()
                                                   : std::filesystem::path( "." );
    if ( !std::filesystem::is_directory( directory ) )
    {
        error = "Directory does not exist: " + directory.string();
        return {};
    }

    std::string expression;
    for ( const char c : path.filename().string() )
    {
        if ( c == '*' ) expression += "[0-9]+";
        else
        {
            if ( std::string( R"(\.^$|()[]{}+?)" ).find( c ) != std::string::npos )
                expression += '\\';
            expression += c;
        }
    }
    const std::regex pattern( expression );
    std::vector<std::string> files;
    for ( const auto& entry : std::filesystem::directory_iterator( directory ) )
    {
        if ( entry.is_regular_file() &&
             std::regex_match( entry.path().filename().string(), pattern ) )
            files.push_back( entry.path().string() );
    }
    std::sort( files.begin(), files.end() );
    if ( files.empty() ) error = "No regular file matches: " + wildcard;
    return files;
}

/*  "member:N"（N は 0 以上の整数）かどうか。
 *  アンサンブルメンバーの粒子を指す statistic である。 */
bool IsEnsembleMemberStatistic( const std::string& statistic )
{
    static const char tag[] = "member:";
    if ( statistic.rfind( tag, 0 ) != 0 ) return false;
    const std::string id = statistic.substr( sizeof( tag ) - 1 );
    if ( id.empty() ) return false;
    return std::all_of( id.begin(), id.end(),
        []( unsigned char c ) { return std::isdigit( c ) != 0; } );
}

std::string NormalizeStatisticName( const std::string& statistic )
{
    const auto first = std::find_if_not( statistic.begin(), statistic.end(),
        []( unsigned char c ) { return std::isspace( c ) != 0; } );
    const auto last = std::find_if_not( statistic.rbegin(), statistic.rend(),
        []( unsigned char c ) { return std::isspace( c ) != 0; } ).base();
    if ( first >= last ) return {};

    std::string normalized( first, last );
    std::transform( normalized.begin(), normalized.end(), normalized.begin(),
        []( unsigned char c ) { return static_cast<char>( std::tolower( c ) ); } );

    /*  "member:N" は統計量名ではなくメンバー指定なので、正規化せず素通しする。
     *  ここで潰すと受信側（EnsembleStatisticsParameter の処理）で
     *  statistic が採用されず、メンバーを切り替えても表示が変わらない。 */
    if ( IsEnsembleMemberStatistic( normalized ) ) return normalized;

    if ( normalized == "average" || normalized == "avg" || normalized == "mean" )
        return "mean";
    if ( normalized == "variance" ) return "variance";
    if ( normalized == "cv" || normalized == "cov" ||
         normalized == "coefficient_variation" ||
         normalized == "coefficient of variation" ||
         normalized == "coefficient-of-variation" )
        return "cv";
    return {};
}

std::vector<EnsembleTransferFunction>* StatisticTransferFunctionArray(
    ParticleProperty& particle_property,
    const std::string& statistic )
{
    const std::string normalized = NormalizeStatisticName( statistic );
    /*  メンバー個別の伝達関数は持たないため、平均用の伝達関数で描く。
     *  値域もメンバー間で大きく変わらない想定である。 */
    if ( IsEnsembleMemberStatistic( normalized ) )
        return &particle_property.m_mean_transfer_function_array;
    if ( normalized == "mean" ) return &particle_property.m_mean_transfer_function_array;
    if ( normalized == "variance" ) return &particle_property.m_variance_transfer_function_array;
    if ( normalized == "cv" ) return &particle_property.m_coefficient_of_variation_transfer_function_array;
    return nullptr;
}

int HistogramSum( const vismodule::UInt64* histogram )
{
    int sum = 0;
    if ( histogram == nullptr ) return sum;
    for ( int i = 0; i < DEFAULT_NBINS; ++i )
    {
        sum += static_cast<int>( histogram[i] );
    }
    return sum;
}

int RangeModeValue( const EnsembleTransferFunction::ServerRangeMode mode )
{
    return static_cast<int>( mode );
}

int RangeModeValue( const NamedTransferFunction::ServerRangeMode mode )
{
    return static_cast<int>( mode );
}

double RoundToEightDecimalPlaces( const double value )
{
    constexpr double scale = 100000000.0;
    return std::round( value * scale ) / scale;
}

void LogRangeModeMismatch(
    const NamedTransferFunction& tf,
    const std::string& statistic )
{
    if ( tf.m_server_color_range_mode == tf.m_server_opacity_range_mode ) return;

    std::cout << "[Server][EnsembleStatisticsParameter] statistic=" << statistic
              << " color/opacity range mode mismatch. Use color range mode."
              << " color=" << RangeModeValue( tf.m_server_color_range_mode )
              << " opacity=" << RangeModeValue( tf.m_server_opacity_range_mode )
              << std::endl;
}

void LogRangeMismatch(
    const std::string& statistic,
    const char* range_name,
    const double color_min,
    const double color_max,
    const double opacity_min,
    const double opacity_max )
{
    if ( color_min == opacity_min && color_max == opacity_max ) return;

    std::cout << "[Server][EnsembleStatisticsParameter] statistic=" << statistic
              << " color/opacity " << range_name << " range mismatch. Use color range."
              << " color=[" << color_min << ", " << color_max << "]"
              << " opacity=[" << opacity_min << ", " << opacity_max << "]"
              << std::endl;
}

nlohmann::json ColorMapJson( const vismodule::ColorMap& color_map )
{
    nlohmann::json map = nlohmann::json::array();
    const auto& table = color_map.table();
    for ( size_t i = 0; i + 2 < table.size(); i += 3 )
    {
        nlohmann::json rgb = nlohmann::json::array();
        rgb.push_back( static_cast<int>( table[i] ) );
        rgb.push_back( static_cast<int>( table[i + 1] ) );
        rgb.push_back( static_cast<int>( table[i + 2] ) );
        map.push_back( std::move( rgb ) );
    }
    return map;
}

nlohmann::json OpacityMapJson( const vismodule::OpacityMap& opacity_map )
{
    nlohmann::json map = nlohmann::json::array();
    const auto& table = opacity_map.table();
    for ( size_t i = 0; i < table.size(); ++i )
    {
        map.push_back( static_cast<float>( table[i] ) );
    }
    return map;
}

void DebugStatisticTransferFunctionArray(
    const std::string& statistic,
    const std::vector<EnsembleTransferFunction>& transfer_functions )
{
    std::cout << "[Server][EnsembleStatisticsParameter][debug] statistic=" << statistic
              << ", transfer_functions.size=" << transfer_functions.size() << std::endl;
    if ( transfer_functions.empty() )
    {
        std::cout << "[Server][EnsembleStatisticsParameter][debug] statistic=" << statistic
                  << " has no transfer functions. No patches can be generated." << std::endl;
        return;
    }

    for ( size_t i = 0; i < transfer_functions.size(); ++i )
    {
        const EnsembleTransferFunction& tf = transfer_functions[i];
        std::cout << "[Server][EnsembleStatisticsParameter][debug]"
                  << " statistic=" << statistic
                  << " index=" << i
                  << " bins=" << DEFAULT_NBINS
                  << " sum=" << HistogramSum( tf.opacityHistogram() )
                  << " range=[" << tf.serverMinValue()
                  << ", " << tf.serverMaxValue() << "]"
                  << std::endl;
    }
}

void AppendStatisticTransferFunctionPatches(
    nlohmann::json& data,
    const std::string& statistic,
    const std::vector<EnsembleTransferFunction>& transfer_functions,
    const bool include_history )
{
    for ( size_t i = 0; i < transfer_functions.size(); ++i )
    {
        if ( i != 0 )
        {
            std::cout << "[Server][EnsembleStatisticsParameter] skip statistic=" << statistic
                      << ", index=" << i << ", reason=unsupported index" << std::endl;
            continue;
        }

        const EnsembleTransferFunction& tf = transfer_functions[i];
        const double server_min = tf.serverMinValue();
        const double server_max = tf.serverMaxValue();
        const double user_min = tf.userMinValue();
        const double user_max = tf.userMaxValue();

        if ( include_history && ( !std::isfinite( server_min ) || !std::isfinite( server_max ) ) )
        {
            std::cout << "[Server][EnsembleStatisticsParameter] skip statistic=" << statistic
                      << ", index=" << i << ", reason=non-finite range" << std::endl;
            continue;
        }
        if ( include_history && server_min > server_max )
        {
            std::cout << "[Server][EnsembleStatisticsParameter] skip statistic=" << statistic
                      << ", index=" << i << ", reason=min > max" << std::endl;
            continue;
        }

        nlohmann::json patch;
        patch[Protocol::Key::Statistic] = statistic;
        patch[Protocol::Key::EnsembleVariable] = tf.m_variable;
        patch[Protocol::Key::EnsembleUserRangeMode] = RangeModeValue( tf.m_server_range_mode );
        patch[Protocol::Key::EnsembleUserRangeMin] = user_min;
        patch[Protocol::Key::EnsembleUserRangeMax] = user_max;
        patch[Protocol::Key::EnsembleColorMap] = ColorMapJson( tf.colorMap() );
        patch[Protocol::Key::EnsembleOpacityMap] = OpacityMapJson( tf.opacityMap() );

        if ( include_history )
        {
            patch[Protocol::Key::EnsembleServerRangeMin] = RoundToEightDecimalPlaces( server_min );
            patch[Protocol::Key::EnsembleServerRangeMax] = RoundToEightDecimalPlaces( server_max );

            nlohmann::json opacity_histogram = nlohmann::json::array();
            const vismodule::UInt64* opacity_hist = tf.opacityHistogram();
            for ( int j = 0; j < DEFAULT_NBINS; ++j )
            {
                opacity_histogram.push_back( static_cast<int>( opacity_hist[j] ) );
            }
            patch[Protocol::Key::EnsembleHistogram] = std::move( opacity_histogram );
        }

        data.push_back( std::move( patch ) );
    }
}

nlohmann::json BuildEnsembleStatisticsParameter(
    const ParticleProperty& particle_property,
    const std::string& statistic,
    const bool include_history = true )
{
    nlohmann::json data = nlohmann::json::array();
    if ( include_history )
    {
        DebugStatisticTransferFunctionArray(
            "average",
            particle_property.m_mean_transfer_function_array );
    }
    AppendStatisticTransferFunctionPatches(
        data,
        "average",
        particle_property.m_mean_transfer_function_array,
        include_history );
    if ( include_history )
    {
        DebugStatisticTransferFunctionArray(
            "variance",
            particle_property.m_variance_transfer_function_array );
    }
    AppendStatisticTransferFunctionPatches(
        data,
        "variance",
        particle_property.m_variance_transfer_function_array,
        include_history );
    if ( include_history )
    {
        DebugStatisticTransferFunctionArray(
            "cv",
            particle_property.m_coefficient_of_variation_transfer_function_array );
    }
    AppendStatisticTransferFunctionPatches(
        data,
        "cv",
        particle_property.m_coefficient_of_variation_transfer_function_array,
        include_history );

    const std::string normalized_statistic = NormalizeStatisticName( statistic );
    std::string client_statistic = "average";
    if ( IsEnsembleMemberStatistic( normalized_statistic ) )
    {
        /*  メンバー指定はそのまま返す。クライアントが選択状態を復元できるようにする。 */
        client_statistic = normalized_statistic;
    }
    else if ( normalized_statistic == "variance" )
    {
        client_statistic = "variance";
    }
    else if ( normalized_statistic == "cv" )
    {
        client_statistic = "cv";
    }

    nlohmann::json msg;
    msg[Protocol::Key::Event] = Protocol::Events::EnsembleStatisticsParameter;
    msg[Protocol::Key::Statistic] = client_statistic;
    // 常用対数モードの現在値。接続直後のクライアントがチェックボックスを復元できるよう
    // root レベルで送る（クライアント→サーバの LogScaleStatistics と同じキー）。
    msg[Protocol::Key::LogScaleStatistics] = particle_property.m_log_scale_statistics;
    // アンサンブルメンバー数。クライアントが Member 選択肢を作るのに使う。
    msg[Protocol::Key::NumEnsemble] = particle_property.m_num_ensemble;
    // メンバー粒子出力の現在値。接続直後のクライアントがチェックボックスを復元できるよう
    // root レベルで送る（クライアント→サーバの MemberOutput と同じキー）。
    msg[Protocol::Key::MemberOutput] = particle_property.m_member_output_enabled;
    msg[Protocol::Key::Data] = std::move( data );
    return msg;
}

void ApplyTransferFunctionPatch( EnsembleTransferFunction& tf, const nlohmann::json& patch )
{
    bool range_changed = false;
    bool color_map_changed = false;
    bool opacity_map_changed = false;

    if ( patch.contains( Protocol::Key::EnsembleVariable ) )
    {
        tf.m_variable = patch[Protocol::Key::EnsembleVariable].get<std::string>();
    }
    if ( patch.contains( Protocol::Key::EnsembleUserRangeMode ) )
    {
        tf.m_server_range_mode =
            static_cast<EnsembleTransferFunction::ServerRangeMode>(
                patch[Protocol::Key::EnsembleUserRangeMode].get<int>() );
        range_changed = true;
    }
    if ( patch.contains( Protocol::Key::EnsembleUserRangeMin ) )
    {
        tf.m_user_variable_min = patch[Protocol::Key::EnsembleUserRangeMin].get<double>();
        range_changed = true;
    }
    if ( patch.contains( Protocol::Key::EnsembleUserRangeMax ) )
    {
        tf.m_user_variable_max = patch[Protocol::Key::EnsembleUserRangeMax].get<double>();
        range_changed = true;
    }
    if ( patch.contains( Protocol::Key::EnsembleColorMap ) && patch[Protocol::Key::EnsembleColorMap].is_array() )
    {
        std::vector<vismodule::UInt8> c_table;
        c_table.reserve( 256 * 3 );
        for ( const auto& rgbArr : patch[Protocol::Key::EnsembleColorMap] )
        {
            if ( rgbArr.is_array() && rgbArr.size() == 3 )
            {
                c_table.push_back( static_cast<vismodule::UInt8>( rgbArr[0].get<int>() ) );
                c_table.push_back( static_cast<vismodule::UInt8>( rgbArr[1].get<int>() ) );
                c_table.push_back( static_cast<vismodule::UInt8>( rgbArr[2].get<int>() ) );
            }
        }
        vismodule::ValueArray<vismodule::UInt8> cc_table( c_table );
        vismodule::ColorMap color_map( cc_table );
        if ( tf.m_server_range_mode == EnsembleTransferFunction::ServerRangeMode::UserRange )
        {
            color_map.setRange( tf.m_user_variable_min, tf.m_user_variable_max );
        }
        else if ( tf.m_server_range_mode == EnsembleTransferFunction::ServerRangeMode::ServerSide )
        {
            color_map.setRange( tf.m_server_variable_min, tf.m_server_variable_max );
        }
        tf.setColorMap( color_map );
        color_map_changed = true;
    }
    if ( range_changed && !color_map_changed )
    {
        auto color_map = tf.colorMap();
        if ( tf.m_server_range_mode == EnsembleTransferFunction::ServerRangeMode::UserRange )
        {
            color_map.setRange( tf.m_user_variable_min, tf.m_user_variable_max );
        }
        else if ( tf.m_server_range_mode == EnsembleTransferFunction::ServerRangeMode::ServerSide )
        {
            color_map.setRange( tf.m_server_variable_min, tf.m_server_variable_max );
        }
        tf.setColorMap( color_map );
    }

    if ( patch.contains( Protocol::Key::EnsembleOpacityMap ) && patch[Protocol::Key::EnsembleOpacityMap].is_array() )
    {
        std::vector<float> o_table;
        o_table.reserve( 256 );
        for ( const auto& v : patch[Protocol::Key::EnsembleOpacityMap] ) o_table.push_back( v.get<float>() );
        vismodule::ValueArray<float> oo_table( o_table );
        vismodule::OpacityMap opacity_map( oo_table );
        if ( tf.m_server_range_mode == EnsembleTransferFunction::ServerRangeMode::UserRange )
        {
            opacity_map.setRange( tf.m_user_variable_min, tf.m_user_variable_max );
        }
        else if ( tf.m_server_range_mode == EnsembleTransferFunction::ServerRangeMode::ServerSide )
        {
            opacity_map.setRange( tf.m_server_variable_min, tf.m_server_variable_max );
        }
        tf.setOpacityMap( opacity_map );
        opacity_map_changed = true;
    }
    if ( range_changed && !opacity_map_changed )
    {
        auto opacity_map = tf.opacityMap();
        if ( tf.m_server_range_mode == EnsembleTransferFunction::ServerRangeMode::UserRange )
        {
            opacity_map.setRange( tf.m_user_variable_min, tf.m_user_variable_max );
        }
        else if ( tf.m_server_range_mode == EnsembleTransferFunction::ServerRangeMode::ServerSide )
        {
            opacity_map.setRange( tf.m_server_variable_min, tf.m_server_variable_max );
        }
        tf.setOpacityMap( opacity_map );
}
}

} // namespace

Server::Server(int port)
    : m_port(port)
    , m_glyph_property(new GlyphProperty())
    , m_multi_volume_property_list(new MultiVolumePropertyList())
    , m_particle_property(new ParticleProperty())
    , m_pol_property(new PlotOverLineProperty())
    , m_pot_property(new PlotOverTimeProperty())
    , m_objects(new std::vector<ObjectInfoExtractor::ObjectInfo>())
{
#ifndef CPU_VER
    MPI_Comm_size( MPI_COMM_WORLD, &m_mpi_size );
    MPI_Comm_rank( MPI_COMM_WORLD, &m_mpi_rank );
#else
	m_mpi_size = 1;
    m_mpi_rank = 0;
#endif

    m_particle_property->m_camera = new vismodule::Camera();
    m_particle_property->m_camera->setWindowSize(620, 620); // FIXME:クライアント側から送信されるようになったら削除
    m_particle_property->m_transfunc_synthesizer = new TransferFunctionSynthesizer();

    m_last_step_monitor_is_running     = true;
    m_plot_over_time_sender_is_running = true;

    m_u_web_sockets.ws<PerSocket>("/binary",
        {
            .upgrade = [this](uWS::HttpResponse<SSL>* res, uWS::HttpRequest* req, struct us_socket_context_t* context)
            {
                onUpgrade(res, req, context, SocketType::Binary);
            },
            .open = [this](uWS::WebSocket<false, true, PerSocket>* ws)
            {
                onOpen(ws, SocketType::Binary);
            },
            .message = [this](uWS::WebSocket<false, true, PerSocket>* ws, std::string_view message, uWS::OpCode opCode)
            {
                onMessage(ws, message, opCode);
            },
            .dropped = [](uWS::WebSocket<false, true, PerSocket>* ws, std::string_view, uWS::OpCode) { std::cout << "[Server-binary] dropped" << std::endl; },
            .drain = [](uWS::WebSocket<false, true, PerSocket>* ws) { std::cout << "[Server-binary] drain" << std::endl; },
            .ping = [](uWS::WebSocket<false, true, PerSocket>* ws, std::string_view) { std::cout << "[Server-binary] ping" << std::endl; },
            .pong = [](uWS::WebSocket<false, true, PerSocket>* ws, std::string_view) { std::cout << "[Server-binary] pong" << std::endl; },
            .close = [this](uWS::WebSocket<false, true, PerSocket>* ws, int code, std::string_view message)
            {
                std::cout << "[Server-binary] close" << std::endl;
                onClose(ws, code, message);
            }
        });

    m_u_web_sockets.ws<PerSocket>("/text",
        {
            .maxPayloadLength = 256 * 1024,
            .upgrade = [this](uWS::HttpResponse<SSL>* res, uWS::HttpRequest* req, struct us_socket_context_t* context)
            {
                onUpgrade(res, req, context, SocketType::Text);
            },
            .open = [this](uWS::WebSocket<false, true, PerSocket>* ws)
            {
                onOpen(ws, SocketType::Text);
            },
            .message = [this](uWS::WebSocket<false, true, PerSocket>* ws, std::string_view message, uWS::OpCode opCode)
            {
                onMessage(ws, message, opCode);
            },
            .dropped = [](uWS::WebSocket<false, true, PerSocket>* ws, std::string_view, uWS::OpCode) { std::cout << "[Server-text] dropped" << std::endl; },
            .drain = [this](uWS::WebSocket<false, true, PerSocket>* ws) { flushPOTSnapshot(ws); },
            .ping = [](uWS::WebSocket<false, true, PerSocket>* ws, std::string_view) { std::cout << "[Server-text] ping" << std::endl; },
            .pong = [](uWS::WebSocket<false, true, PerSocket>* ws, std::string_view) { std::cout << "[Server-text] pong" << std::endl; },
            .close = [this](uWS::WebSocket<false, true, PerSocket>* ws, int code, std::string_view message)
            {
                std::cout << "[Server-text] close" << std::endl;
                onClose(ws, code, message);
            }
        });

    m_u_web_sockets.listen(m_port, [this](auto* token)
    {
        if (token) { std::cout << "[Server] Listening on port " << m_port << std::endl; }
        else { std::cerr << "[Server] Failed to listen on port " << m_port << std::endl; }
    }).run();
}

Server::~Server()
{
    // m_last_step_monitor_is_runningの値の変更はm_last_step_monitor_threadから見ることができる
    // m_last_step_monitor_threadのwhile文の終了条件はm_last_step_monitor_is_runningの値がtrueであること
    // m_last_step_monitor_is_runningをfalseにすることでm_last_step_monitor_threadを終了する
    m_last_step_monitor_is_running.store(false);
    if (m_last_step_monitor_thread.joinable()) // スレッドが起動している場合
    {
        m_last_step_monitor_thread.join(); // 終了待ち
    }

    // m_last_step_monitor_threadと同様
    m_plot_over_time_sender_is_running.store(false);
    if (m_plot_over_time_sender_thread.joinable())
    {
        m_plot_over_time_sender_thread.join();
    }

    reset();
}

void Server::reset()
{
    if( !m_objects ) { return; }

    for( auto& info : *m_objects )
    {
        ServerObjectUtils::DestroyObject( info );
    }

    m_objects->clear();
    m_objects->shrink_to_fit();

    // FIXME:以下In-Situモードのみ
    // FIXME:"Waiting for simulation object generation "でている間にresetが機能しない。
    // FIXME:LastStepMonitorLoopを止める必要がある
    std::cout << "[Server] reset(): destroyed and cleared all objects" << std::endl;
}

void Server::onUpgrade(uWS::HttpResponse<SSL>* res, uWS::HttpRequest* req, struct us_socket_context_t* context, SocketType socketType)
{
    std::string_view url = req->getUrl();
    std::string_view query = req->getQuery();

    // UUID抽出
    std::string uuid;
    auto pos = query.find("uuid=");
    if (pos != std::string_view::npos)
    {
        uuid = std::string(query.substr(pos + 5));
    }

    if (uuid.empty())
    {
        std::cout << "[upgrade] Missing UUID" << std::endl;
        res->end("Missing UUID");
        return;
    }

    // ClientState 準備
    if (m_clients.find(uuid) == m_clients.end())
    {
        auto client = std::make_shared<ClientState>();
        client->userUUID = uuid;
        client->userID = m_next_user_id++;
        m_clients.emplace(uuid, std::move(client));
    }

    auto clientState = m_clients[uuid];

    // PerSocket に共通データをセット
    PerSocket per_socket;
    per_socket.state = clientState;

    // WebSocket アップグレード
    res->template upgrade<PerSocket>(
        std::move(per_socket),
        req->getHeader("sec-websocket-key"),
        req->getHeader("sec-websocket-protocol"),
        req->getHeader("sec-websocket-extensions"),
        context
    );

    if (socketType == SocketType::Binary) std::cout << "[Server-binary]upgrade UUID=" << uuid << ", URL=" << url << std::endl;
    if (socketType == SocketType::Text) std::cout << "[Server-text]  upgrade UUID=" << uuid << ", URL=" << url << std::endl;
}

void Server::onOpen(uWS::WebSocket<false, true, PerSocket>* ws, SocketType socketType)
{
    if (socketType == SocketType::Binary)
    {
        std::cout << "[Server-binary] open" << std::endl;
        ws->subscribe(k_binary_topic);
    }
    else if (socketType == SocketType::Text)
    {
        std::cout << "[Server-text] open" << std::endl;
        ws->subscribe(k_text_topic);
    }

    auto* ps = ws->getUserData();
    if (!ps || !ps->state) return;

    if (socketType == SocketType::Binary) { ps->state->binary_ws = ws; }
    if (socketType == SocketType::Text)
    {
        ps->state->text_ws = ws;
        if ( !m_pot_dataset_id.empty() &&
             ws->send( potSnapshot().dump(), uWS::OpCode::TEXT ) == uWS::WebSocket<false, true, PerSocket>::DROPPED )
            ps->state->pot_snapshot_pending = true;
    }

    if (socketType == SocketType::Text)
    {
        if (auto client = m_clients[ps->state->userUUID]; client && client->text_ws)
        {
            nlohmann::json msg;
            msg[Protocol::Key::Event] = Protocol::Events::Join;
            msg[Protocol::Key::UserID] = client->userID;
            m_u_web_sockets.publish(k_text_topic, msg.dump(), uWS::OpCode::TEXT);
            {
                nlohmann::json msg;
                msg[Protocol::Key::Event] = Protocol::Events::ID;
                msg[Protocol::Key::UserID] = client->userID;
                std::vector<int> loggedInUserIDs;
                msg[Protocol::Key::OperatorID] = nullptr;
                for (const auto& [uuid, loggedIn] : m_clients)
                {
                    if (!loggedIn->text_ws) continue;
                    loggedInUserIDs.push_back(loggedIn->userID);
                    if (loggedIn->isOperator) msg[Protocol::Key::OperatorID] = loggedIn->userID;
                }
                std::sort(loggedInUserIDs.begin(), loggedInUserIDs.end());
                msg[Protocol::Key::LoggedInUserIDs] = loggedInUserIDs;
                ws->getUserData()->state->text_ws->send(msg.dump(), uWS::OpCode::TEXT);
            }
        }
    }
}

void Server::onMessage(uWS::WebSocket<false, true, PerSocket>* ws, std::string_view msg, uWS::OpCode)
{
    auto received = nlohmann::json::parse(msg);
    auto state = ws->getUserData()->state;
    // Dispatch incoming messages FIFO on this same loop thread, outside uWS's
    // automatically corked receive callback. This lets long synchronous CS work
    // send each POT sample immediately. No MPI thread or POT task queue is used.
    m_u_web_sockets.getLoop()->defer([this, ws, state, received = std::move(received)]() {
        if ( state && ( state->text_ws == ws || state->binary_ws == ws ) )
            dispatchMessage( ws, received );
    });
}

void Server::dispatchMessage(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received)
{
    if (received.contains(Protocol::Key::Event))
    {
        const std::string event = received[Protocol::Key::Event].get<std::string>();

        if (event == "Template") std::cout << __LINE__ << std::endl;
        else if (event == Protocol::Events::TransferOperator)              transferOperator(ws, received);
        else if (event == Protocol::Events::Chat)                          chat(ws, received);
        else if (event == Protocol::Events::ShareView)                     shareView(ws, received);
        else if (event == Protocol::Events::SharePoint)                    sharePoint(ws, received);
        else if (event == Protocol::Events::Initialize)                    initialize(ws, received);
        else if (event == Protocol::Events::RequestDataAt)                 requestDataAt(ws, received);
        else if (event == Protocol::Events::TimeStepControlParameter)      receiveTimeStepControlParameter(ws, received);
        else if (event == Protocol::Events::GlyphParameter)                receiveGlyphParameter(ws, received);
        else if (event == Protocol::Events::ObjectInfoParameter)           receiveObjectInfoParameter(ws, received);
        else if (event == Protocol::Events::ServerSideSameTimeStepReplace) receiveServerSideSameTimeStepReplace(ws, received);
        else if (event == Protocol::Events::PlotOverLineParameter)         receivePlotOverLineParameter(ws, received);
        else if (event == Protocol::Events::PlotOverTimeParameter)         receivePlotOverTimeParameter(ws, received);
        else if (event == Protocol::Events::TransferFunctionParameter)     receiveTransferFunctionParameter(ws, received);
        else if (event == Protocol::Events::EnsembleStatisticsParameter)   receiveEnsembleStatisticsParameter(ws, received);
        else if (event == Protocol::Events::RepetitionLevelParameter)      receiveRepetitionLevelParameter(ws, received);
        else if (event == "fileList")                                      fileList(ws, received);
        else if (event == Protocol::Events::SelectedFile)                  selectedFile(ws, received);
        else if (event == Protocol::Events::ObjectDelete)                  receiveObjectDelete(ws, received);        
        else std::cout << "[Server] Unknown Event : " << event << std::endl;
    }
}

void Server::onClose(uWS::WebSocket<false, true, PerSocket>* ws, int /*code*/, std::string_view /*msg*/)
{
    auto* ps = ws->getUserData();
    if (!ps || !ps->state) return;

    auto uuid = ps->state->userUUID;
    auto userID = ps->state->userID;
    auto isOperator = ps->state->isOperator;

    const bool leaving = ps->state->text_ws == ws;
    if (ps->state->binary_ws == ws) { ps->state->binary_ws = nullptr; }
    if (leaving) { ps->state->text_ws = nullptr; }

    if (leaving)
    {
        if (isOperator)
        {
            std::shared_ptr<ClientState> newClient = nullptr;
            int minID = -1;
            for (auto& [otherUUID, client] : m_clients)
            {
                if (!client->text_ws) continue;
                if (minID == -1 || client->userID < minID)
                {
                    minID = client->userID;
                    newClient = client;
                }
            }

            if (newClient)
            {
                assignOperator(userID, newClient->userID);
            }
            ps->state->isOperator = false;
        }
        nlohmann::json msg;
        msg[Protocol::Key::Event] = Protocol::Events::Left;
        msg[Protocol::Key::UserID] = userID;
        m_u_web_sockets.publish(k_text_topic, msg.dump(), uWS::OpCode::TEXT);
    }

    if (!ps->state->binary_ws && !ps->state->text_ws)
    {
        m_clients.erase(uuid);
        std::cout << "[Server] Removed client UUID=" << uuid << std::endl;

        if( m_clients.empty() )
        {
            reset();
        }
    }
}

// 要求元へ処理失敗を返す。GUI など要求 ID のない送信には従来どおり応答しない。
static void sendCommunicationError(uWS::WebSocket<false, true, PerSocket>* ws,
                                   const nlohmann::json& request, const char* message)
{
    const auto id = request.find(Protocol::Key::RequestId);
    if (id == request.end() || !id->is_string() || id->get_ref<const std::string&>().empty()) return;
    const nlohmann::json response{
        {Protocol::Key::Event, request.at(Protocol::Key::Event)},
        {Protocol::Key::RequestId, *id},
        {Protocol::Key::Status, false},
        {Protocol::Key::Message, message}
    };
    ws->send(response.dump(), uWS::OpCode::TEXT);
}

// 状態更新を配信し、要求元には同じ更新を成功応答として一度だけ送る。
void Server::publishCommunication(const nlohmann::json& message,
                                  uWS::WebSocket<false, true, PerSocket>* sender,
                                  const nlohmann::json& requestId)
{
    if (sender && requestId.is_string() && !requestId.get_ref<const std::string&>().empty())
    {
        auto response = message;
        response[Protocol::Key::RequestId] = requestId;
        response[Protocol::Key::Status] = true;
        sender->send(response.dump(), uWS::OpCode::TEXT);
        sender->publish(k_text_topic, message.dump(), uWS::OpCode::TEXT);
        return;
    }
    m_u_web_sockets.publish(k_text_topic, message.dump(), uWS::OpCode::TEXT);
}

void Server::transferOperator(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received)
{
    // std::cout << "[Server] transfer operator" << std::endl;
    const auto& state = ws->getUserData()->state;
    if (state->text_ws != ws || !state->isOperator)
        return sendCommunicationError(ws, received, "Only the current operator can transfer operator control.");

    const auto target = received.find(Protocol::Key::TargetID);
    if (target == received.end() || !target->is_number_integer() ||
        *target < 0 || *target > (std::numeric_limits<int>::max)())
        return sendCommunicationError(ws, received, "Specify a valid target User ID.");

    const int targetID = target->get<int>();
    if (targetID == state->userID)
        return sendCommunicationError(ws, received, "You cannot transfer yourself.");
    if (!assignOperator(state->userID, targetID, ws, received.value(std::string(Protocol::Key::RequestId), nlohmann::json{})))
        sendCommunicationError(ws, received, "The target User ID is not logged in.");
}

void Server::chat(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received)
{
    // std::cout << "[Server] chat" << std::endl;
    const auto& state = ws->getUserData()->state;
    if (state->text_ws != ws) return;
    const auto text = received.find(Protocol::Key::Text);
    if (text == received.end() || !text->is_string() || text->get_ref<const std::string&>().empty())
        return sendCommunicationError(ws, received, "Specify a nonempty chat message.");

    nlohmann::json msg;
    msg[Protocol::Key::Event] = Protocol::Events::Chat;
    msg[Protocol::Key::UserID] = state->userID;
    msg[Protocol::Key::Text] = *text;

    publishCommunication(msg, ws, received.value(std::string(Protocol::Key::RequestId), nlohmann::json{}));
}

void Server::shareView(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received)
{
    // std::cout << "[Server] share view" << std::endl;
    const auto& state = ws->getUserData()->state;
    if (state->text_ws != ws) return;
    const auto matrix = received.find(Protocol::Key::Matrix);
    if (matrix == received.end() || !matrix->is_array() || matrix->size() != 4)
        return sendCommunicationError(ws, received, "Specify a 4 by 4 view matrix.");
    for (const auto& row : *matrix)
    {
        if (!row.is_array() || row.size() != 4 || !std::all_of(row.begin(), row.end(), [](const auto& value) {
                return value.is_number() && std::abs(value.template get<double>()) <= (std::numeric_limits<float>::max)();
            }))
            return sendCommunicationError(ws, received, "Specify a 4 by 4 view matrix with finite float values.");
    }

    nlohmann::json msg;
    msg[Protocol::Key::Event] = Protocol::Events::ShareView;
    msg[Protocol::Key::UserID] = state->userID;
    msg[Protocol::Key::Matrix] = *matrix;

    publishCommunication(msg, ws, received.value(std::string(Protocol::Key::RequestId), nlohmann::json{}));
}

void Server::sharePoint(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received)
{
    const bool hasXYZD =
        received.contains(Protocol::Key::X) &&
        received.contains(Protocol::Key::Y) &&
        received.contains(Protocol::Key::Z) &&
        received.contains(Protocol::Key::Dx) &&
        received.contains(Protocol::Key::Dy) &&
        received.contains(Protocol::Key::Dz);

    const bool hasEnableOnly = received.contains(Protocol::Key::Enable);

    if (!hasXYZD && !hasEnableOnly) { return; }

    nlohmann::json msg;
    msg[Protocol::Key::Event] = Protocol::Events::SharePoint;
    msg[Protocol::Key::UserID] = ws->getUserData()->state->userID;

    if (hasXYZD)
    {
        msg[Protocol::Key::X] = received[Protocol::Key::X];
        msg[Protocol::Key::Y] = received[Protocol::Key::Y];
        msg[Protocol::Key::Z] = received[Protocol::Key::Z];
        msg[Protocol::Key::Dx] = received[Protocol::Key::Dx];
        msg[Protocol::Key::Dy] = received[Protocol::Key::Dy];
        msg[Protocol::Key::Dz] = received[Protocol::Key::Dz];
    }
    else
    {
        msg[Protocol::Key::Enable] = received[Protocol::Key::Enable];
    }

    ws->publish(k_text_topic, msg.dump(), uWS::OpCode::TEXT);
}

void Server::initialize(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received)
{
    // std::cout << "[Server] initialize" << std::endl;

    int VizMode = received[Protocol::Key::VizMode];
    SamplingType samplingType = static_cast<SamplingType>( received.at( Protocol::Key::SamplingType ).get<int>() );

    const std::string request_id =
        received.value( std::string( Protocol::Key::RequestId ), std::string() );
    const bool displayInitializedObjects = received.value( std::string( Protocol::Key::IsDisplay ), false );
    const auto send_initialize_status = [&]( const char* status,
                                             const std::string& message,
                                             const char* required_file_type = "" )
    {
        nlohmann::json response;
        response[Protocol::Key::Event] = Protocol::Events::Initialize;
        response[Protocol::Key::RequestId] = request_id;
        response[Protocol::Key::Status] = status;
        response[Protocol::Key::Message] = message;
        if ( required_file_type[0] != '\0' )
            response[Protocol::Key::RequiredFileType] = required_file_type;
        ws->send( response.dump(), uWS::OpCode::TEXT );
    };

    std::string volumeDataFilePath = received[Protocol::Key::VolumeDataFilePath];
    std::string transferFunctionFilePath = received[Protocol::Key::TransferFunctionFilePath];

    std::vector<std::string> uuids;
    const auto& uuidNode = received.at(Protocol::Key::UUID);
    uuids = uuidNode.get<std::vector<std::string>>();
    std::string pointObjectUUID = uuids[0];
    std::string glyphObjectUUID = uuids[1];

    std::vector<ObjectInfoExtractor::Format> formats;
    const auto& formatNode = received.at(Protocol::Key::Format);
    formats = formatNode.get<std::vector<ObjectInfoExtractor::Format>>();
    ObjectInfoExtractor::Format pointObjectFormat = formats[0];
    ObjectInfoExtractor::Format glyphObjectFormat = formats[1];

    std::string volumeDataNativeFilePath = Worker::toNativePath(volumeDataFilePath);
    std::string transferFunctionNativeFilePath = Worker::toNativePath(transferFunctionFilePath);
    std::filesystem::path fileSystemPath(volumeDataNativeFilePath);
    std::string volumeDataFileName = fileSystemPath.stem().string();
    std::string volumeDataFileExtension = fileSystemPath.extension().string();
    std::string camConnectivityNativeFilePath;
    std::vector<std::string> slacModeNativeFilePaths;

#ifdef EXTEND_FILE_FORMAT
    if ( pointObjectFormat == ObjectInfoExtractor::Format::ClientServerPointObject &&
         ( volumeDataFileExtension == ".nc" || volumeDataFileExtension == ".ncdf" ) )
    {
        using kvs::ExtendedFileFormat::Netcdf;
        using kvs::ExtendedFileFormat::NetcdfFileInfo;
        using kvs::ExtendedFileFormat::NetcdfInputRole;

        std::string primary_probe_path = volumeDataNativeFilePath;
        std::vector<std::string> primary_paths = { primary_probe_path };
        if ( primary_probe_path.find( '*' ) != std::string::npos )
        {
            std::string error;
            const auto paths = ExpandNumericWildcard( primary_probe_path, error );
            if ( paths.empty() )
            {
                send_initialize_status( "Error", error );
                return;
            }
            primary_probe_path = paths.front();
            primary_paths = paths;
        }

        NetcdfFileInfo file_info;
        if ( !Netcdf::Probe( primary_probe_path, file_info ) )
        {
            send_initialize_status( "Unsupported", "Unsupported NetCDF input." );
            return;
        }
        if ( file_info.input_role == NetcdfInputRole::CamPoints )
        {
            const std::string path = received.value(
                std::string( Protocol::Key::CamConnectivityFilePath ), std::string() );
            if ( path.empty() )
            {
                send_initialize_status(
                    "NeedsCamConnectivity", "CAM connectivity file is required.", "CAM" );
                return;
            }
            camConnectivityNativeFilePath = Worker::toNativePath( path );
            if ( !std::filesystem::is_regular_file( camConnectivityNativeFilePath ) )
            {
                send_initialize_status(
                    "Error", "CAM connectivity file does not exist or is not a regular file.",
                    "CAM" );
                return;
            }
            kvs::ExtendedFileFormat::NetcdfReadOptions options;
            options.cam_connectivity_filename = camConnectivityNativeFilePath;
            for ( const auto& primary_path : primary_paths )
            {
                Netcdf candidate( primary_path, options );
                if ( candidate.isFailure() )
                {
                    send_initialize_status(
                        "Error", "CAM connectivity is incompatible with the points file.",
                        "CAM" );
                    return;
                }
                if ( candidate.gridType() ==
                     kvs::ExtendedFileFormat::NetcdfGridType::PolyData )
                {
                    send_initialize_status(
                        "SurfaceOnly", "The CAM input contains a single-layer surface dataset." );
                    return;
                }
            }
        }
        else if ( file_info.input_role == NetcdfInputRole::CamConnectivity )
        {
            send_initialize_status(
                "Unsupported", "CAM connectivity cannot be used as the primary input." );
            return;
        }
        else if ( file_info.input_role == NetcdfInputRole::SlacMesh )
        {
            const std::string pattern = received.value(
                std::string( Protocol::Key::SlacModeFilePattern ), std::string() );
            if ( pattern.empty() )
            {
                send_initialize_status(
                    "NeedsSlacModes", "SLAC mode file or wildcard is required.", "SLAC" );
                return;
            }
            const std::string native_pattern = Worker::toNativePath( pattern );
            if ( native_pattern.find( '*' ) == std::string::npos )
            {
                if ( std::filesystem::is_regular_file( native_pattern ) )
                    slacModeNativeFilePaths.push_back( native_pattern );
            }
            else
            {
                std::string error;
                slacModeNativeFilePaths = ExpandNumericWildcard( native_pattern, error );
            }
            if ( slacModeNativeFilePaths.empty() )
            {
                send_initialize_status(
                    "Error", "No regular SLAC mode file matches the specified path.", "SLAC" );
                return;
            }

            std::vector<kvs::ExtendedFileFormat::SlacTimeStepFile> modes;
            std::string error;
            if ( !Netcdf::ResolveSlacModes(
                     primary_probe_path, slacModeNativeFilePaths, modes, error ) )
            {
                send_initialize_status( "Error", error, "SLAC" );
                return;
            }
            slacModeNativeFilePaths.clear();
            for ( const auto& mode : modes ) slacModeNativeFilePaths.push_back( mode.path );
        }
        else if ( file_info.input_role == NetcdfInputRole::SlacMode )
        {
            send_initialize_status(
                "Unsupported", "A SLAC mode cannot be used as the primary input." );
            return;
        }

        if ( file_info.input_role != NetcdfInputRole::SlacMesh )
        {
            kvs::ExtendedFileFormat::NetcdfReadOptions options;
            options.cam_connectivity_filename = camConnectivityNativeFilePath;
            for ( const auto& path : primary_paths )
            {
                std::vector<double> internal_times;
                std::string error;
                if ( Netcdf::TimeSteps( path, options, internal_times, error ) &&
                     internal_times.size() > 1 )
                {
                    std::cerr << "WARNING: NetCDF file contains multiple internal time steps."
                              << std::endl;
                    std::cerr << "WARNING: Only the first internal time step will be used: "
                              << path << std::endl;
                }
            }
        }
    }
#endif

    if (pointObjectFormat == ObjectInfoExtractor::Format::ClientServerPointObject)
    {
#ifndef EXTEND_FILE_FORMAT
        if (volumeDataFileExtension != ".pfl" && volumeDataFileExtension != ".pfi")
        {
            std::string message = "The server does not support the volume input format.";
            if ( volumeDataFileExtension == ".nc" || volumeDataFileExtension == ".ncdf" ||
                 volumeDataFileExtension == ".vtm" || volumeDataFileExtension == ".vtu" ||
                 volumeDataFileExtension == ".vti" || volumeDataFileExtension == ".pvtu" ||
                 volumeDataFileExtension == ".inp" || volumeDataFileExtension == ".case" )
            {
                message = "This PBVR server was built with EXTEND_FILE_FORMAT disabled.\n"
                          "Reading " + volumeDataFileExtension + " volume input requires extended file format support.\n"
                          "Rebuild the PBVR server with EXTEND_FILE_FORMAT enabled.\n";
#if defined(_WIN32)
                message += "Build guide (Windows)\n"
                           "  Japanese: https://github.com/CCSEPBVR/CS-IS-PBVR/wiki/BuildWindows_JP\n"
                           "  English: https://github.com/CCSEPBVR/CS-IS-PBVR/wiki/BuildWindows_EN";
#elif defined(__APPLE__)
                message += "Build guide (macOS)\n"
                           "  Japanese: https://github.com/CCSEPBVR/CS-IS-PBVR/wiki/BuildMac_JP\n"
                           "  English: https://github.com/CCSEPBVR/CS-IS-PBVR/wiki/BuildMac_EN";
#elif defined(__linux__)
                message += "Build guide (Linux)\n"
                           "  Japanese: https://github.com/CCSEPBVR/CS-IS-PBVR/wiki/BuildLinux_JP\n"
                           "  English: https://github.com/CCSEPBVR/CS-IS-PBVR/wiki/BuildLinux_EN";
#else
                message += "Build guides: https://github.com/CCSEPBVR/CS-IS-PBVR/wiki";
#endif
            }
            std::cout << "ERROR: " << message << std::endl;
            send_initialize_status( "Unsupported", message );
            return;
        }
#endif
        bool isFileLoadSuccess = true;
        MultiVolumePropertyList candidate_multi_volume_property_list;

        // ファイルパスにワイルドカードが含まれている場合
        if (volumeDataNativeFilePath.find('*') != std::string::npos)
        {
            auto dir = fileSystemPath.parent_path();
            auto filename = fileSystemPath.filename().string();

            // ディレクトリが存在する場合
            if (std::filesystem::exists(dir))
            {
                // アスタリスクを数値の正規表現に変換
                std::string regexStr = std::regex_replace(filename, std::regex("\\*"), "[0-9]+");
                std::cout << "regexStr:" << regexStr << std::endl;
                std::regex pattern(regexStr);
                bool isFileFound = false;

                // ディレクトリ内のファイルを走査
                for (const auto& entry : std::filesystem::directory_iterator(dir))
                {
                    if (std::regex_match(entry.path().filename().string(), pattern))
                    {
                        isFileFound = true;
                        std::cout << "INFO: The volume object file is found.(rank:" << m_mpi_rank << ")" << std::endl;
                    }
                }

                // ファイルが見つからなかった場合
                if (!isFileFound)
                {
                    std::cerr << "ERROR: The volume object file doesn't exist.(rank:" << m_mpi_rank << ")" << std::endl;
                    std::cerr << "INFO: volume object file: " << volumeDataNativeFilePath << "(rank:" << m_mpi_rank << ")" << std::endl;
                    isFileLoadSuccess = false;
                }
            }
            // ディレクトリが存在しない場合
            else
            {
                std::cerr << "ERROR: The directory for the volume object file path doesn't exist.(rank:" << m_mpi_rank << ")" << std::endl;
                std::cerr << "INFO: Directory path: " << dir << "(rank:" << m_mpi_rank << ")" << std::endl;
                isFileLoadSuccess = false;
            }
        }
        // ファイルパスにワイルドカードが含まれていない場合
        else
        {
            if (!std::filesystem::exists(volumeDataNativeFilePath))
            {
                std::cerr << "ERROR: The volume object file doesn't exist.(rank:" << m_mpi_rank << ")" << std::endl;
                std::cerr << "INFO: volume object file: " << volumeDataNativeFilePath << "(rank:" << m_mpi_rank << ")" << std::endl;
                isFileLoadSuccess = false;
            }
        }

        // 伝達関数のファイルパスが指定されていて、そのファイルが存在しない場合
        if ((transferFunctionNativeFilePath != "") && !std::filesystem::exists(transferFunctionNativeFilePath))
        {
            std::cerr << "ERROR: The transfer function file doesn't exist.(rank:" << m_mpi_rank << ")" << std::endl;
            std::cerr << "INFO: transfer function file: " << transferFunctionNativeFilePath << "(rank:" << m_mpi_rank << ")" << std::endl;
            send_initialize_status( "Error", "The transfer function file does not exist." );
            return;
        }

        if ( isFileLoadSuccess )
        {
            candidate_multi_volume_property_list.loadVolumeDataFile(
                volumeDataNativeFilePath,
                camConnectivityNativeFilePath,
                slacModeNativeFilePaths );
        }

        if (candidate_multi_volume_property_list.m_list.size() <= 0)
        {
            std::cerr << "ERROR: Failed to load the volume object file.(rank:" << m_mpi_rank << ")" << std::endl;
            std::cerr << "INFO: volume object file: " << volumeDataNativeFilePath << "(rank:" << m_mpi_rank << ")" << std::endl;
            isFileLoadSuccess = false;
        }

        if (!isFileLoadSuccess)
        {
            send_initialize_status( "Error", "Failed to load the volume input." );
            return;
        }

        ParticleProperty candidate_particle_property = *m_particle_property;
        GlyphProperty candidate_glyph_property = *m_glyph_property;
        PlotOverLineProperty candidate_pol_property = *m_pol_property;

        // InitialStepCS内のcollective通信へ全rankが同時に入れるよう先に通知する。
        if ( m_mpi_size > 1 )
        {
            SendInitialStepSignal( volumeDataNativeFilePath, transferFunctionNativeFilePath,
                                   camConnectivityNativeFilePath,
                                   slacModeNativeFilePaths,
                                   candidate_multi_volume_property_list.m_list.front()
                                       .m_time_step_file_paths );
#ifndef CPU_VER
            int master_load_success = 1;
            int all_ranks_loaded = 0;
            MPI_Allreduce( &master_load_success, &all_ranks_loaded, 1, MPI_INT, MPI_MIN,
                           MPI_COMM_WORLD );
            if ( !all_ranks_loaded )
            {
                send_initialize_status(
                    "Error", "A worker rank failed to load the resolved dataset." );
                return;
            }
#endif
        }

        bool master_initialize_success = true;
        std::string master_initialize_error;
        try
        {
            SetDefaultParticleParameterCS(
                transferFunctionNativeFilePath,
                candidate_multi_volume_property_list,
                candidate_particle_property );
            switch( samplingType )
            {
            case SamplingType::Uniform: candidate_particle_property.m_sampling_method = 'u'; break;
            case SamplingType::Metropolis: candidate_particle_property.m_sampling_method = 'm'; break;
            case SamplingType::Rejection: candidate_particle_property.m_sampling_method = 'r'; break;
            default: break;
            }
            InitialStepCS(
                volumeDataNativeFilePath,
                candidate_multi_volume_property_list.m_total_start_steps,
                candidate_particle_property,
                candidate_multi_volume_property_list );
            candidate_glyph_property.m_glyph_flag =
                candidate_multi_volume_property_list.m_total_number_ingredients >= 3;
            SetDefaultGlyphParameterCS( candidate_glyph_property );
            SetDefaultPOLParameterCS( candidate_pol_property );
        }
        catch ( const std::exception& error )
        {
            master_initialize_success = false;
            master_initialize_error = error.what();
        }

        // Workerの一時状態構築が全rankで完了してからcommitする。
        if (m_mpi_size > 1)
        {
#ifndef CPU_VER
            int master_success = master_initialize_success ? 1 : 0;
            int all_ranks_success = 0;
            MPI_Allreduce( &master_success, &all_ranks_success, 1, MPI_INT, MPI_MIN,
                           MPI_COMM_WORLD );
            if ( !all_ranks_success )
            {
                send_initialize_status(
                    "Error", "A worker rank failed to initialize the resolved dataset." );
                return;
            }
#endif
        }
        if ( !master_initialize_success )
        {
            send_initialize_status( "Error", master_initialize_error );
            return;
        }

        std::swap( *m_multi_volume_property_list, candidate_multi_volume_property_list );
        *m_particle_property = candidate_particle_property;
        *m_glyph_property = candidate_glyph_property;
        *m_pol_property = candidate_pol_property;
        m_server_mode = ServerMode::CS;

        SetDefaultPOTParameter(*m_pot_property);

        // 同じパスでも、新しいデータセットとして観測状態を初期化する。
        m_pot_dataset_id = pointObjectUUID;
        m_pot_observation = nullptr;
        m_pot_samples = nlohmann::json::array();
        m_pot_state = "idle";
    }
    else if (pointObjectFormat == ObjectInfoExtractor::Format::InsituServerPointObject)
    {
        if ( !transferFunctionNativeFilePath.empty() )
        {
            std::error_code error;
            if ( !std::filesystem::is_regular_file( transferFunctionNativeFilePath, error ) )
            {
                send_initialize_status( "Error", "The IS transfer function file is not readable." );
                return;
            }
        }

        ParticleMonitor particleMonitor;
        particleMonitor.check();

        int counter = 0;

        // InSituでオブジェクト生成が開始されるまで待機
        while (!particleMonitor.stepExisted())
        {
            particleMonitor.check();
            std::string baseString = "Waiting for simulation object generation ";
            std::cout << "\r" << baseString << std::string((counter % 3), '.') << std::flush;
            std::this_thread::sleep_for(std::chrono::seconds(1));
            counter++;
        }

        MultiVolumePropertyList candidate_multi_volume_property_list;
        ParticleProperty candidate_particle_property = *m_particle_property;
        // 伝達関数の読み込みと書き出しが成功するまで、共有するカメラと合成器を変更しない。
        vismodule::Camera candidate_camera;
        candidate_camera.setWindowSize( m_particle_property->m_camera->windowWidth(),
                                        m_particle_property->m_camera->windowHeight() );
        TransferFunctionSynthesizer candidate_synthesizer( *m_particle_property->m_transfunc_synthesizer );
        candidate_particle_property.m_camera = &candidate_camera;
        candidate_particle_property.m_transfunc_synthesizer = &candidate_synthesizer;
        if ( !SetDefaultParticleParameterIS( candidate_particle_property, candidate_multi_volume_property_list,
                                            transferFunctionNativeFilePath ) )
        {
            std::cerr << "ERROR:Failed to initialize IS particle parameters." << std::endl;
            send_initialize_status( "Error", "Failed to load the IS transfer function file." );
            return;
        }

        switch( samplingType )
        {
        case SamplingType::Uniform:
            candidate_particle_property.m_sampling_method = 'u';
            break;
        case SamplingType::Metropolis:
            candidate_particle_property.m_sampling_method = 'm';
            break;
        case SamplingType::Rejection:
            candidate_particle_property.m_sampling_method = 'r';
            break;
        default:
            break;
        }

        try
        {
            ParameterFileWriter ppw;
            ppw.writeTF2Json( candidate_particle_property );
        }
        catch ( const std::exception& error )
        {
            send_initialize_status( "Error", error.what() );
            return;
        }

        candidate_particle_property.m_camera = m_particle_property->m_camera;
        candidate_particle_property.m_transfunc_synthesizer = m_particle_property->m_transfunc_synthesizer;
        candidate_particle_property.m_camera->setWindowSize( candidate_camera.windowWidth(),
                                                            candidate_camera.windowHeight() );
        auto* synthesizer = candidate_particle_property.m_transfunc_synthesizer;
        synthesizer->setColorFunction( candidate_synthesizer.colorFunction() );
        synthesizer->setOpacityFunction( candidate_synthesizer.opacityFunction() );
        synthesizer->setColorVariable( candidate_synthesizer.colorVariable() );
        synthesizer->setOpacityVariable( candidate_synthesizer.opacityVariable() );

        std::swap( *m_multi_volume_property_list, candidate_multi_volume_property_list );
        *m_particle_property = candidate_particle_property;
        m_server_mode = ServerMode::IS;
        m_pot_dataset_id.clear();
        m_pot_observation = nullptr;
        m_pot_samples = nlohmann::json::array();
        m_pot_state = "idle";

        InitialStepIS(
            m_multi_volume_property_list->m_total_start_steps,
            *m_particle_property,
            *m_multi_volume_property_list
        );

        // NOTE:成分数3以上の場合グリフのデフォルトパラメータを設定
        bool isGlyphEnabled = m_multi_volume_property_list->m_total_number_ingredients >= 3;
        m_glyph_property->m_glyph_flag = isGlyphEnabled;
        SetDefaultGlyphParameterIS(*m_glyph_property);

        // NOTE:プロットオーバーラインのデフォルトパラメータを設定
        SetDefaultPOLParameterIS(*m_pol_property);

        // プロットオーバータイムのデフォルトパラメータを設定
        SetDefaultPOTParameterIS(*m_pot_property);
    }

    // 初期化に必要な読込が完了してから操作権とServer状態を確定する。
    const auto& operatorState = ws->getUserData()->state;
    for (auto& [uuid, client] : m_clients) client->isOperator = (client == operatorState);
    std::cout << "[Server] User[" << ws->getUserData()->state->userID
              << "] operator :" << ws->getUserData()->state->isOperator << std::endl;
    nlohmann::json operatorMsg;
    operatorMsg[Protocol::Key::Event] = Protocol::Events::Operator;
    operatorMsg[Protocol::Key::VizMode] = VizMode;
    operatorMsg[Protocol::Key::UserID] = ws->getUserData()->state->userID;
    operatorMsg[Protocol::Key::IsOperator] = ws->getUserData()->state->isOperator;
    m_u_web_sockets.publish( k_text_topic, operatorMsg.dump(), uWS::OpCode::TEXT );

    // NOTE:以降共通処理
    float min_x = m_multi_volume_property_list->m_total_min_object_coord[0];
    float min_y = m_multi_volume_property_list->m_total_min_object_coord[1];
    float min_z = m_multi_volume_property_list->m_total_min_object_coord[2];
    float max_x = m_multi_volume_property_list->m_total_max_object_coord[0];
    float max_y = m_multi_volume_property_list->m_total_max_object_coord[1];
    float max_z = m_multi_volume_property_list->m_total_max_object_coord[2];

    int start_step = m_multi_volume_property_list->m_total_start_steps;
    int last_step = m_multi_volume_property_list->m_total_last_step;

    { // NOTE:ServerPointObjectのobjectInfoを作成
        nlohmann::json msg;
        msg[Protocol::Key::Event] = Protocol::Events::SelectedFile;

        ObjectInfoExtractor::ObjectInfo objectInfo;
        // 全オブジェクト共通
        objectInfo.uuid = pointObjectUUID;
        objectInfo.tmpIsDisplay = true;
        objectInfo.isDisplay = displayInitializedObjects;
        objectInfo.tmpIsKeepInitial = false;
        objectInfo.isKeepInitial = false;
        objectInfo.tmpIsKeepFinal = false;
        objectInfo.isKeepFinal = false;

        objectInfo.name = volumeDataFileName;
        objectInfo.extension = volumeDataFileExtension;
        objectInfo.directory = volumeDataNativeFilePath;
        objectInfo.format = pointObjectFormat;
        objectInfo.timeStep = std::pair<int, int>(start_step, last_step);
        objectInfo.tmpIsFocus = false;
        objectInfo.isFocus = false;
        objectInfo.minObjectCoord = { min_x, min_y, min_z };
        objectInfo.maxObjectCoord = { max_x, max_y, max_z };
        objectInfo.minExternalCoord = { min_x, min_y, min_z };
        objectInfo.maxExternalCoord = { max_x, max_y, max_z };

        // サーバポイントオブジェクト(ClientServer/In-Situ共通)
        objectInfo.tmpParticleLimit = m_particle_property->m_particle_limit;
        objectInfo.particleLimit    = m_particle_property->m_particle_limit;
        objectInfo.isEnsemble       = ( m_server_mode == ServerMode::IS ) ? m_particle_property->m_is_ensemble : false;
        objectInfo.tmpExtraOpacityFactor = 1.0;
        objectInfo.extraOpacityFactor    = 1.0;

        // サーバポイントオブジェクト(ClientServerのみ)
        objectInfo.numberOfVector = m_multi_volume_property_list->m_total_number_ingredients;
        objectInfo.numberOfElements = m_multi_volume_property_list->m_total_number_elements;
        objectInfo.numberOfSubvolume = m_multi_volume_property_list->m_total_number_subvolumes;
        objectInfo.numberOfNodes = m_multi_volume_property_list->m_total_number_nodes;
        objectInfo.elementType = m_multi_volume_property_list->m_list[0].m_elem_type;
        objectInfo.fileType = m_multi_volume_property_list->m_list[0].m_file_type;
        objectInfo.stepNumber = m_multi_volume_property_list->m_total_number_steps;
        if (m_server_mode == ServerMode::CS)
        {
            objectInfo.tmpCoordinateX = objectInfo.coordinateX = m_particle_property->m_x_synthesis;
            objectInfo.tmpCoordinateY = objectInfo.coordinateY = m_particle_property->m_y_synthesis;
            objectInfo.tmpCoordinateZ = objectInfo.coordinateZ = m_particle_property->m_z_synthesis;
        }
        objectInfo.isExport = false;

        // テスクチャ無しポリゴン(.stlのみ) // FIXME:KVSMLPolygonObjectは不透明度のみ操作できるようにしたほうがいいかもしれません。
        objectInfo.tmpPolygonColor = kvs::RGBColor(128, 128, 128);
        objectInfo.polygonColor = kvs::RGBColor(128, 128, 128);
        objectInfo.tmpPolygonOpacity = 0.5;
        objectInfo.polygonOpacity = 0.5;

        m_objects->push_back(objectInfo);

        // 全オブジェクト共通
        msg[Protocol::Key::UUID] = objectInfo.uuid;
        msg[Protocol::Key::TmpIsDisplay] = objectInfo.tmpIsDisplay;
        msg[Protocol::Key::IsDisplay] = objectInfo.isDisplay;
        msg[Protocol::Key::TmpIsKeepInitial] = objectInfo.tmpIsKeepInitial;
        msg[Protocol::Key::IsKeepInitial] = objectInfo.isKeepInitial;
        msg[Protocol::Key::TmpIsKeepFinal] = objectInfo.tmpIsKeepFinal;
        msg[Protocol::Key::IsKeepFinal] = objectInfo.isKeepFinal;

        msg[Protocol::Key::Name] = objectInfo.name;
        msg[Protocol::Key::Extension] = objectInfo.extension;
        msg[Protocol::Key::Directory] = objectInfo.directory;
        msg[Protocol::Key::Format] = objectInfo.format;
        msg[Protocol::Key::TimeStep] = objectInfo.timeStep;
        msg[Protocol::Key::TmpIsFocus] = objectInfo.tmpIsFocus;
        msg[Protocol::Key::IsFocus] = objectInfo.isFocus;
        msg[Protocol::Key::MinObjectCoord] = { objectInfo.minObjectCoord.x(), objectInfo.minObjectCoord.y(), objectInfo.minObjectCoord.z() };
        msg[Protocol::Key::MaxObjectCoord] = { objectInfo.maxObjectCoord.x(), objectInfo.maxObjectCoord.y(), objectInfo.maxObjectCoord.z() };
        msg[Protocol::Key::MinExternalCoord] = { objectInfo.minExternalCoord.x(), objectInfo.minExternalCoord.y(), objectInfo.minExternalCoord.z() };
        msg[Protocol::Key::MaxExternalCoord] = { objectInfo.maxExternalCoord.x(), objectInfo.maxExternalCoord.y(), objectInfo.maxExternalCoord.z() };

        // サーバポイントオブジェクト(ClientServer/In-Situ共通)
        msg[Protocol::Key::TmpParticleLimit] = objectInfo.tmpParticleLimit;
        msg[Protocol::Key::ParticleLimit] = objectInfo.particleLimit;
        msg[Protocol::Key::IsEnsemble] = objectInfo.isEnsemble;
        // msg[Protocol::Key::TmpExtraOpacityFactor] = objectInfo.tmpExtraOpacityFactor;
        // msg[Protocol::Key::ExtraOpacityFactor]    = objectInfo.extraOpacityFactor;

        // サーバポイントオブジェクト(ClientServerのみ)
        msg[Protocol::Key::NumberOfVector] = objectInfo.numberOfVector;
        msg[Protocol::Key::NumberOfElements] = objectInfo.numberOfElements;
        msg[Protocol::Key::NumberOfSubvolume] = objectInfo.numberOfSubvolume;
        msg[Protocol::Key::NumberOfNodes] = objectInfo.numberOfNodes;
        msg[Protocol::Key::ElementType] = objectInfo.elementType;
        msg[Protocol::Key::FileType] = objectInfo.fileType;
        msg[Protocol::Key::StepNumber] = objectInfo.stepNumber;
        msg[Protocol::Key::TmpCoordinateX] = objectInfo.tmpCoordinateX;
        msg[Protocol::Key::CoordinateX] = objectInfo.coordinateX;
        msg[Protocol::Key::TmpCoordinateY] = objectInfo.tmpCoordinateY;
        msg[Protocol::Key::CoordinateY] = objectInfo.coordinateY;
        msg[Protocol::Key::TmpCoordinateZ] = objectInfo.tmpCoordinateZ;
        msg[Protocol::Key::CoordinateZ] = objectInfo.coordinateZ;
        msg[Protocol::Key::IsExport] = objectInfo.isExport;

        // テスクチャ無しポリゴン(.stlのみ) // FIXME:KVSMLPolygonObjectは不透明度のみ操作できるようにしたほうがいいかもしれません。
        msg[Protocol::Key::TmpPolygonColor] = { objectInfo.tmpPolygonColor.r(), objectInfo.tmpPolygonColor.g(), objectInfo.tmpPolygonColor.b() };
        msg[Protocol::Key::PolygonColor] = { objectInfo.polygonColor.r(), objectInfo.polygonColor.g(), objectInfo.polygonColor.b() };
        msg[Protocol::Key::TmpPolygonOpacity] = objectInfo.tmpPolygonOpacity;
        msg[Protocol::Key::PolygonOpacity] = objectInfo.polygonOpacity;

        m_u_web_sockets.publish(k_text_topic, msg.dump(), uWS::OpCode::TEXT);
    }

    {
        if (m_multi_volume_property_list->m_total_number_ingredients >= 3) // 成分数3以上の時
        {
            {
                nlohmann::json msg;
                msg[Protocol::Key::Event] = Protocol::Events::SelectedFile;

                ObjectInfoExtractor::ObjectInfo objectInfoGlyph;
                // 全オブジェクト共通
                objectInfoGlyph.uuid = glyphObjectUUID;
                objectInfoGlyph.tmpIsDisplay = true;
                objectInfoGlyph.isDisplay = displayInitializedObjects;
                objectInfoGlyph.tmpIsKeepInitial = false;
                objectInfoGlyph.isKeepInitial = false;
                objectInfoGlyph.tmpIsKeepFinal = false;
                objectInfoGlyph.isKeepFinal = false;

                objectInfoGlyph.name = volumeDataFileName;
                objectInfoGlyph.extension = volumeDataFileExtension;
                objectInfoGlyph.directory = volumeDataNativeFilePath;
                objectInfoGlyph.format = glyphObjectFormat;
                objectInfoGlyph.timeStep = std::pair<int, int>(start_step, last_step);
                objectInfoGlyph.tmpIsFocus = false;
                objectInfoGlyph.isFocus = false;
                objectInfoGlyph.minObjectCoord = { min_x, min_y, min_z };
                objectInfoGlyph.maxObjectCoord = { max_x, max_y, max_z };
                objectInfoGlyph.minExternalCoord = { min_x, min_y, min_z };
                objectInfoGlyph.maxExternalCoord = { max_x, max_y, max_z };

                // サーバポイントオブジェクト(ClientServer/In-Situ共通)
                objectInfoGlyph.tmpParticleLimit = 10000000;
                objectInfoGlyph.particleLimit = 10000000;
                objectInfoGlyph.tmpExtraOpacityFactor = 1.0;
                objectInfoGlyph.extraOpacityFactor = 1.0;

                // サーバポイントオブジェクト(ClientServerのみ)
                objectInfoGlyph.numberOfVector = m_multi_volume_property_list->m_total_number_ingredients;
                objectInfoGlyph.numberOfElements = m_multi_volume_property_list->m_total_number_elements;
                objectInfoGlyph.numberOfSubvolume = m_multi_volume_property_list->m_total_number_subvolumes;
                objectInfoGlyph.numberOfNodes = m_multi_volume_property_list->m_total_number_nodes;
                objectInfoGlyph.elementType = m_multi_volume_property_list->m_list[0].m_elem_type;
                objectInfoGlyph.fileType = m_multi_volume_property_list->m_list[0].m_file_type;
                objectInfoGlyph.stepNumber = m_multi_volume_property_list->m_total_number_steps;
                objectInfoGlyph.tmpCoordinateX = "";
                objectInfoGlyph.coordinateX = "";
                objectInfoGlyph.tmpCoordinateY = "";
                objectInfoGlyph.coordinateY = "";
                objectInfoGlyph.tmpCoordinateZ = "";
                objectInfoGlyph.coordinateZ = "";
                objectInfoGlyph.isExport = false;

                // テスクチャ無しポリゴン(.stlのみ) // FIXME:KVSMLPolygonObjectは不透明度のみ操作できるようにしたほうがいいかもしれません。
                objectInfoGlyph.tmpPolygonColor = kvs::RGBColor(128, 128, 128);
                objectInfoGlyph.polygonColor = kvs::RGBColor(128, 128, 128);
                objectInfoGlyph.tmpPolygonOpacity = 0.5;
                objectInfoGlyph.polygonOpacity = 0.5;
                m_objects->push_back(objectInfoGlyph);

                // 全オブジェクト共通
                msg[Protocol::Key::UUID] = objectInfoGlyph.uuid;
                msg[Protocol::Key::TmpIsDisplay] = objectInfoGlyph.tmpIsDisplay;
                msg[Protocol::Key::IsDisplay] = objectInfoGlyph.isDisplay;
                msg[Protocol::Key::TmpIsKeepInitial] = objectInfoGlyph.tmpIsKeepInitial;
                msg[Protocol::Key::IsKeepInitial] = objectInfoGlyph.isKeepInitial;
                msg[Protocol::Key::TmpIsKeepFinal] = objectInfoGlyph.tmpIsKeepFinal;
                msg[Protocol::Key::IsKeepFinal] = objectInfoGlyph.isKeepFinal;

                msg[Protocol::Key::Name] = objectInfoGlyph.name;
                msg[Protocol::Key::Extension] = objectInfoGlyph.extension;
                msg[Protocol::Key::Directory] = objectInfoGlyph.directory;
                msg[Protocol::Key::Format] = objectInfoGlyph.format;
                msg[Protocol::Key::TimeStep] = objectInfoGlyph.timeStep;
                msg[Protocol::Key::TmpIsFocus] = objectInfoGlyph.tmpIsFocus;
                msg[Protocol::Key::IsFocus] = objectInfoGlyph.isFocus;
                msg[Protocol::Key::MinObjectCoord] = { objectInfoGlyph.minObjectCoord.x(), objectInfoGlyph.minObjectCoord.y(), objectInfoGlyph.minObjectCoord.z() };
                msg[Protocol::Key::MaxObjectCoord] = { objectInfoGlyph.maxObjectCoord.x(), objectInfoGlyph.maxObjectCoord.y(), objectInfoGlyph.maxObjectCoord.z() };
                msg[Protocol::Key::MinExternalCoord] = { objectInfoGlyph.minExternalCoord.x(), objectInfoGlyph.minExternalCoord.y(), objectInfoGlyph.minExternalCoord.z() };
                msg[Protocol::Key::MaxExternalCoord] = { objectInfoGlyph.maxExternalCoord.x(), objectInfoGlyph.maxExternalCoord.y(), objectInfoGlyph.maxExternalCoord.z() };

                // サーバポイントオブジェクト(ClientServer/In-Situ共通)
                msg[Protocol::Key::TmpParticleLimit] = objectInfoGlyph.tmpParticleLimit;
                msg[Protocol::Key::ParticleLimit] = objectInfoGlyph.particleLimit;
                // msg[Protocol::Key::TmpExtraOpacityFactor] = objectInfoGlyph.tmpExtraOpacityFactor;
                // msg[Protocol::Key::ExtraOpacityFactor]    = objectInfoGlyph.extraOpacityFactor;

                // サーバポイントオブジェクト(ClientServerのみ)
                msg[Protocol::Key::NumberOfVector] = objectInfoGlyph.numberOfVector;
                msg[Protocol::Key::NumberOfElements] = objectInfoGlyph.numberOfElements;
                msg[Protocol::Key::NumberOfSubvolume] = objectInfoGlyph.numberOfSubvolume;
                msg[Protocol::Key::NumberOfNodes] = objectInfoGlyph.numberOfNodes;
                msg[Protocol::Key::ElementType] = objectInfoGlyph.elementType;
                msg[Protocol::Key::FileType] = objectInfoGlyph.fileType;
                msg[Protocol::Key::StepNumber] = objectInfoGlyph.stepNumber;
                msg[Protocol::Key::TmpCoordinateX] = objectInfoGlyph.tmpCoordinateX;
                msg[Protocol::Key::CoordinateX] = objectInfoGlyph.coordinateX;
                msg[Protocol::Key::TmpCoordinateY] = objectInfoGlyph.tmpCoordinateY;
                msg[Protocol::Key::CoordinateY] = objectInfoGlyph.coordinateY;
                msg[Protocol::Key::TmpCoordinateZ] = objectInfoGlyph.tmpCoordinateZ;
                msg[Protocol::Key::CoordinateZ] = objectInfoGlyph.coordinateZ;
                msg[Protocol::Key::IsExport] = objectInfoGlyph.isExport;

                // テスクチャ無しポリゴン(.stlのみ) // FIXME:KVSMLPolygonObjectは不透明度のみ操作できるようにしたほうがいいかもしれません。
                msg[Protocol::Key::TmpPolygonColor] = { objectInfoGlyph.tmpPolygonColor.r(), objectInfoGlyph.tmpPolygonColor.g(), objectInfoGlyph.tmpPolygonColor.b() };
                msg[Protocol::Key::PolygonColor] = { objectInfoGlyph.polygonColor.r(), objectInfoGlyph.polygonColor.g(), objectInfoGlyph.polygonColor.b() };
                msg[Protocol::Key::TmpPolygonOpacity] = objectInfoGlyph.tmpPolygonOpacity;
                msg[Protocol::Key::PolygonOpacity] = objectInfoGlyph.polygonOpacity;

                m_u_web_sockets.publish(k_text_topic, msg.dump(), uWS::OpCode::TEXT);
            }
        }
    }
    nlohmann::json msg;
    msg[Protocol::Key::Event] = Protocol::Events::Initialize;
    msg[Protocol::Key::RequestId] = request_id;
    msg[Protocol::Key::Status] = "ReadyVolume";
    msg[Protocol::Key::Message] = "Initialization completed.";

    // Transfer Function
    nlohmann::json transferFunctions = nlohmann::json::array();
    const int tf_number = m_particle_property->m_transfunc_array.size();
    const int tf_resolution = 256;

    for (size_t i = 0; i < tf_number; ++i)
    {
        nlohmann::json tf;

        // Color
        tf[Protocol::Key::ColorFunction] = "C" + std::to_string(i + 1);
        tf[Protocol::Key::ColorVariable] = m_particle_property->m_transfunc_array[i].m_color_variable;
        tf[Protocol::Key::ColorRangeMode] = static_cast<std::uint8_t>(m_particle_property->m_transfunc_array[i].m_server_color_range_mode);
        tf[Protocol::Key::ColorUserRangeMin] = m_particle_property->m_transfunc_array[i].userColorMinValue();
        tf[Protocol::Key::ColorUserRangeMax] = m_particle_property->m_transfunc_array[i].userColorMaxValue();
        tf[Protocol::Key::ColorServerRangeMin] = m_particle_property->m_transfunc_array[i].serverColorMinValue();
        tf[Protocol::Key::ColorServerRangeMax] = m_particle_property->m_transfunc_array[i].serverColorMaxValue();

        nlohmann::json color_map_json = nlohmann::json::array();
        auto color_table = m_particle_property->m_transfunc_array[i].colorMap().table();
        const std::uint8_t* cptr = color_table.pointer();

        for (int j = 0; j < tf_resolution; ++j)
        {
            color_map_json.push_back(
                {
                    cptr[j * 3 + 0],
                    cptr[j * 3 + 1],
                    cptr[j * 3 + 2]
                });
        }
        tf[Protocol::Key::ColorMap] = color_map_json;

        constexpr int histogram_resolution = 256;

        {
            nlohmann::json color_histogram_json = nlohmann::json::array();
            const vismodule::UInt64* hist = m_particle_property->m_transfunc_array[i].colorHistogram();

            for (int j = 0; j < tf_resolution; ++j)
            {
                color_histogram_json.push_back(static_cast<int>(hist[j]));
            }
            tf[Protocol::Key::ColorHistogram] = color_histogram_json;
        }

        // Opacity
        tf[Protocol::Key::OpacityFunction] = "O" + std::to_string(i + 1);
        tf[Protocol::Key::OpacityVariable] = m_particle_property->m_transfunc_array[i].m_opacity_variable;
        tf[Protocol::Key::OpacityRangeMode] = static_cast<std::uint8_t>(m_particle_property->m_transfunc_array[i].m_server_opacity_range_mode);
        tf[Protocol::Key::OpacityUserRangeMin] = m_particle_property->m_transfunc_array[i].userOpacityMinValue();
        tf[Protocol::Key::OpacityUserRangeMax] = m_particle_property->m_transfunc_array[i].userOpacityMaxValue();
        tf[Protocol::Key::OpacityServerRangeMin] = m_particle_property->m_transfunc_array[i].serverOpacityMinValue();
        tf[Protocol::Key::OpacityServerRangeMax] = m_particle_property->m_transfunc_array[i].serverOpacityMaxValue();

        nlohmann::json opacity_map_json = nlohmann::json::array();
        auto opacity_table = m_particle_property->m_transfunc_array[i].opacityMap().table();
        const float* optr = opacity_table.pointer();

        for (int j = 0; j < tf_resolution; ++j)
        {
            opacity_map_json.push_back(optr[j]);
        }
        tf[Protocol::Key::OpacityMap] = opacity_map_json;

        {
            nlohmann::json opacity_histogram_json = nlohmann::json::array();
            const vismodule::UInt64* hist = m_particle_property->m_transfunc_array[i].opacityHistogram();

            for (int j = 0; j < tf_resolution; ++j)
            {
                opacity_histogram_json.push_back(static_cast<int>(hist[j]));
            }
            tf[Protocol::Key::OpacityHistogram] = opacity_histogram_json;
        }

        transferFunctions.push_back(tf);
    }

    nlohmann::json transferFunctionParameter;
    transferFunctionParameter["TFNumber"] = m_particle_property->m_transfunc_array.size();
    transferFunctionParameter[Protocol::Key::ColorSynthesizer] = m_particle_property->m_color_transfer_function_synthesis;
    transferFunctionParameter[Protocol::Key::OpacitySynthesizer] = m_particle_property->m_opacity_transfer_function_synthesis;
    transferFunctionParameter[Protocol::Key::Data] = transferFunctions;
    msg[Protocol::Key::TransferFunctionParameter] = std::move(transferFunctionParameter);

    // Glyph
    // NOTE:成分数3以上の場合グリフのデフォルトパラメータを送信
    if (m_multi_volume_property_list->m_total_number_ingredients >= 3)
    {
        msg[Protocol::Key::GlyphParameter] = glyphSnapshot(*m_glyph_property);
        if (m_server_mode == ServerMode::CS)
            msg[Protocol::Key::GlyphRefreshProtocolVersion] = Protocol::GlyphRefresh::Version;
    }

    // PlotOverLine
    nlohmann::json plotOverLineParameter;
    plotOverLineParameter[Protocol::Key::Enable] = m_pol_property->m_plot_flag;
    plotOverLineParameter[Protocol::Key::Resolution] = m_pol_property->m_sampling_size;
    plotOverLineParameter[Protocol::Key::Target] = toVariableIndex(m_pol_property->m_plot_variable);
    plotOverLineParameter[Protocol::Key::StartCoords] = m_pol_property->m_start_point;
    plotOverLineParameter[Protocol::Key::EndCoords] = m_pol_property->m_end_point;
    msg[Protocol::Key::PlotOverLineParameter] = std::move(plotOverLineParameter);

    // PlotOverTime
    nlohmann::json plotOverTimeParameter;
    plotOverTimeParameter[Protocol::Key::Enable] = m_pot_property->m_plot_flag;
    plotOverTimeParameter[Protocol::Key::Coords] = m_pot_property->m_target_point;
    if ( m_server_mode == ServerMode::CS ) plotOverTimeParameter = potSnapshot();
    msg[Protocol::Key::PlotOverTimeParameter] = std::move(plotOverTimeParameter);

    if (m_server_mode == ServerMode::IS)
    {
        msg[Protocol::Key::RepeatLevel] = static_cast<int>(m_particle_property->m_repeat_level);
    }

    m_u_web_sockets.publish(k_text_topic, msg.dump(), uWS::OpCode::TEXT);

    if ( m_server_mode == ServerMode::IS )
    {
        nlohmann::json ensembleStatisticsParameter =
            BuildEnsembleStatisticsParameter( *m_particle_property, m_current_ensemble_statistic );
        size_t data_size = 0;
        if ( ensembleStatisticsParameter.contains( Protocol::Key::Data ) &&
             ensembleStatisticsParameter.at( Protocol::Key::Data ).is_array() )
        {
            data_size = ensembleStatisticsParameter.at( Protocol::Key::Data ).size();
        }
        std::cout << "[Server][EnsembleStatisticsParameter] initialize publish patches="
                  << data_size << std::endl;
        m_u_web_sockets.publish( k_text_topic, ensembleStatisticsParameter.dump(), uWS::OpCode::TEXT );
    }

    // ISの場合state.txtを監視しLAST_STEPが更新されたらクライアントにLAST_STEPを送信するスレッドを起動する
    if (m_server_mode == ServerMode::IS)
    {
        // スレッドがすでに起動している場合は二重起動しない
        if (m_last_step_monitor_thread.joinable())
        {
            std::cout << "WARNING:Last step monitor is already started." << std::endl;
        }
        else
        {
            m_last_step_monitor_thread = std::thread([this]() { this->LastStepMonitorLoop(); });
        }

        // m_last_step_monitor_threadと同様
        if (m_plot_over_time_sender_thread.joinable())
        {
            std::cout << "WARNING:Plot Over Time Sender is already started." << std::endl;
        }
        else
        {
            m_plot_over_time_sender_thread = std::thread([this]() { this->PlotOverTimeSenderLoop(); });
        }
    }
}

void Server::requestDataAt(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received)
{
    // std::cout << "[Server] request data at" << std::endl;
    const auto requestId = received.find(Protocol::Key::RequestId);
    const bool glyphRefresh = requestId != received.end();
    const auto requester = glyphRefresh ? ws->getUserData()->state : nullptr;
    using Socket = uWS::WebSocket<false, true, PerSocket>;
    const auto sendRefreshError = [](Socket* socket, const std::string& id, const char* message)
    {
        const nlohmann::json response{
            {Protocol::Key::Event, Protocol::Events::RequestDataAt},
            {Protocol::Key::RequestId, id}, {Protocol::Key::Status, false}, {Protocol::Key::Message, message}
        };
        socket->send(response.dump(), uWS::OpCode::TEXT);
    };
    std::string refreshId;
    if (glyphRefresh)
    {
        if (!requestId->is_string()) return;
        refreshId = requestId->get<std::string>();
        if (!Protocol::GlyphRefresh::isRequestId(refreshId)) return;
        if (!requester || requester->text_ws != ws) return;
        if (!requester->binary_ws || !requester->isOperator || m_server_mode != ServerMode::CS)
            return sendRefreshError(ws, refreshId, "Glyph refresh requires a connected CS operator.");
        const auto step = received.find(Protocol::Key::TimeStep);
        if (step == received.end() || !step->is_number_integer() ||
            step->get<double>() < 0 || step->get<double>() > (std::numeric_limits<int>::max)())
            return sendRefreshError(ws, refreshId, "Invalid Glyph refresh time step.");
        for (const auto key : {Protocol::Key::ResultMinObjectCoords, Protocol::Key::ResultMaxObjectCoords})
        {
            const auto coords = received.find(key);
            if (coords == received.end() || !coords->is_array() || coords->size() != 3 ||
                !std::all_of(coords->begin(), coords->end(), [](const nlohmann::json& value) {
                    return value.is_number() &&
                           std::abs(value.get<double>()) <= (std::numeric_limits<float>::max)();
                }))
                return sendRefreshError(ws, refreshId, "Invalid Glyph refresh coordinates.");
        }
    }
    const auto requesterBinary = requester ? requester->binary_ws : nullptr;
    const int& timeStep = received[Protocol::Key::TimeStep];

    const auto& minJson = received.at(Protocol::Key::ResultMinObjectCoords);
    const auto& maxJson = received.at(Protocol::Key::ResultMaxObjectCoords);
    kvs::Vec3 minObjectCoords(minJson[0].get<float>(), minJson[1].get<float>(), minJson[2].get<float>());
    kvs::Vec3 maxObjectCoords(maxJson[0].get<float>(), maxJson[1].get<float>(), maxJson[2].get<float>());
    const bool is_ensemble_request =
        m_server_mode == ServerMode::IS && m_particle_property && m_particle_property->m_is_ensemble;
    const std::string statistic = is_ensemble_request ? m_current_ensemble_statistic : "normal";
    std::cout << "[Server][RequestDataAt] received timestep=" << timeStep
              << ", statistic=" << statistic
              << ", mode=" << ( m_server_mode == ServerMode::IS ? "IS" : "CS" )
              << ", objects=" << ( m_objects ? m_objects->size() : 0 )
              << std::endl;

    Worker worker(timeStep, m_objects, minObjectCoords, maxObjectCoords, m_server_mode, m_particle_property, m_glyph_property, m_pol_property, m_multi_volume_property_list, statistic);
    worker.setDoneCallBack([this, ws, timeStep, is_ensemble_request, requester, requesterBinary, refreshId, sendRefreshError]() {
        std::vector<char> buffer = pack(timeStep);
        std::cout << "[Server][RequestDataAt] packed bytes=" << buffer.size()
                  << ", timestep=" << timeStep << std::endl;

        // バイナリ送信
        m_u_web_sockets.getLoop()->defer([buffer = std::move(buffer), this, ws, requester, requesterBinary, refreshId, sendRefreshError]() {
            const std::string_view body(buffer.data(), buffer.size());
            if (requester)
            {
                // 要求元への ID 付きデータと、他クライアントへの従来形式を分ける。
                if (requester->text_ws != ws || requester->binary_ws != requesterBinary) return;
                using namespace Protocol::GlyphRefresh;
                std::string frame;
                frame.reserve(HeaderSize + body.size());
                frame.append(Magic);
                frame.push_back(static_cast<char>(Version));
                frame.append(refreshId);
                const auto length = static_cast<std::uint64_t>(body.size());
                for (std::size_t i = LengthSize; i > 0; --i)
                    frame.push_back(static_cast<char>((length >> ((i - 1) * 8)) & 0xff));
                frame.append(body);
                requesterBinary->publish(k_binary_topic, body, uWS::OpCode::BINARY);
                if (ws->send(frame, uWS::OpCode::BINARY) == Socket::DROPPED && requester->text_ws == ws)
                    sendRefreshError(ws, refreshId, "Could not send the Glyph refresh data.");
                return;
            }
            std::cout << "[Server][Binary] publish UUID + PointObjects bytes=" << buffer.size() << std::endl;
            const bool published = m_u_web_sockets.publish(k_binary_topic, body, uWS::OpCode::BINARY);
            std::cout << "[Server][Binary] publish result=" << published << std::endl;
        });

        nlohmann::json msg;
        msg[Protocol::Key::Event] = Protocol::Events::RequestDataAt;

        // Plot Over Line Prameter
        if (m_pol_property->m_plot_flag)
        {
            std::unique_ptr<vismodule::KVSMLObjectPlotOverLine> kvsml_object_pol;
            bool isSendEnabled = true;

            if (m_server_mode == ServerMode::CS)
            {
                std::string file_path;
                for (const auto& info : *m_objects)
                {
                    if (info.format == ObjectInfoExtractor::Format::ClientServerPointObject)
                    {
                        file_path = Worker::toNativePath(info.directory);
                        break;
                    }
                }

                // ボリュームデータの開始タイムステップ、最終タイムステップの範囲内でのみPOLを生成する
                const int volumeStartStep = m_multi_volume_property_list->m_total_start_steps;
                const int volumeLastStep  = m_multi_volume_property_list->m_total_last_step;

                if ((timeStep >= volumeStartStep) && (timeStep <= volumeLastStep))
                {
                    SendGeneratePlorOverLineSignal(file_path, timeStep);
                    kvsml_object_pol = GeneratePOLCS(file_path, timeStep, *m_pol_property, *m_multi_volume_property_list);
                }
            }
            else if (m_server_mode == ServerMode::IS)
            {
                ParticleMonitor pm;
                pm.check();

                if (pm.stepExisted())
                {
                    // 粒子データの開始タイムステップ、最新タイムステップの範囲内でのみPOLを生成する
                    const int pointStartStep  = pm.particleStatusFile().getStartTimeStep();
                    const int pointLatestStep = pm.particleStatusFile().getLatestTimeStep();

                    if ((timeStep >= pointStartStep) && (timeStep <= pointLatestStep))
                    {
                        kvsml_object_pol = std::make_unique<vismodule::KVSMLObjectPlotOverLine>();
                        isSendEnabled = GeneratePOLIS(timeStep, *m_pol_property, kvsml_object_pol);
                    }
                }
            }

            if (kvsml_object_pol && isSendEnabled)
            {
                const std::size_t resolution = kvsml_object_pol->values_on_line().size();

                std::vector<float>   valuesOnLine(resolution);
                std::vector<float>   xAxis(resolution);
                std::vector<uint8_t> maskU8(resolution);

                std::memcpy(valuesOnLine.data(), kvsml_object_pol->values_on_line().pointer(), kvsml_object_pol->values_on_line().byteSize());

                std::memcpy(xAxis.data(), kvsml_object_pol->x_axis().pointer(), kvsml_object_pol->x_axis().byteSize());

                const auto& m = kvsml_object_pol->mask();
                const auto* mp = m.pointer();
                for (size_t i = 0; i < resolution; ++i)
                {
                    maskU8[i] = mp[i] ? 1 : 0;
                }

                nlohmann::json plotOverLineParameter;
                plotOverLineParameter[Protocol::Key::TimeStep] = timeStep;
                plotOverLineParameter[Protocol::Key::ValueOnLine] = valuesOnLine;
                plotOverLineParameter[Protocol::Key::XAxis] = xAxis;
                plotOverLineParameter[Protocol::Key::Mask] = maskU8;
                msg[Protocol::Key::PlotOverLineParameter] = std::move(plotOverLineParameter);
            }
        }

        // Always evaluate POT after the POL position, including when POL is off.
        // This call runs the entire time range before another generation can start.
        if ( m_server_mode == ServerMode::CS ) generatePOTCS();

        // Transfer Function
        ParticleProperty* tmpParticleProperty = nullptr;
        bool step_transfer_function_available = true;
        bool step_ensemble_transfer_function_available = true;
        bool transfer_function_history_available = true;
        bool ensemble_history_available = true;

        if (m_server_mode == ServerMode::CS)
        {
            tmpParticleProperty = m_particle_property;
        }
        else // m_server_mode == ServerMode::IS
        {
            tmpParticleProperty = new ParticleProperty();
            tmpParticleProperty->m_camera = new vismodule::Camera();
            tmpParticleProperty->m_camera->setWindowSize(620, 620); // FIXME:クライアント側から送信されるようになったら削除
            tmpParticleProperty->m_transfunc_synthesizer = new TransferFunctionSynthesizer();

            const char *envBuf = NULL;
            std::string visParamDir;
            std::string tfJsonPath;

            envBuf = std::getenv("VIS_PARAM_DIR");

            if (envBuf == NULL) {
                visParamDir = "./";
            }
            else {
                visParamDir = envBuf;
                if (visParamDir[visParamDir.size() - 1] != '/') {
                    visParamDir += "/";
                }
            }

            tfJsonPath = visParamDir;

            envBuf = std::getenv("TF_NAME");

            std::stringstream step;
            step << '_' << std::setw( 5 ) << std::setfill( '0' ) << timeStep;

            if (envBuf == NULL) {
                tfJsonPath     += "default" + step.str() + ".json";
            }
            else {
                tfJsonPath     += envBuf;
                tfJsonPath     += step.str() + ".json";
            }

            std::cout << "[Server][RequestDataAt][TF] read path=" << tfJsonPath
                      << ", exists=" << std::filesystem::exists( tfJsonPath )
                      << std::endl;

            ParameterFileReader ppr;
            step_transfer_function_available =
                ppr.readTransferFunctionFromJson(tfJsonPath.c_str(), *tmpParticleProperty);
            step_ensemble_transfer_function_available =
                step_transfer_function_available &&
                !tmpParticleProperty->m_mean_transfer_function_array.empty() &&
                !tmpParticleProperty->m_variance_transfer_function_array.empty() &&
                !tmpParticleProperty->m_coefficient_of_variation_transfer_function_array.empty();
            if ( !step_transfer_function_available )
            {
                std::cout << "================================================================" << std::endl;
                std::cout << "[WARN] Failed to load step transfer function json."
                          << " timestep=" << timeStep
                          << " path=" << tfJsonPath
                          << " reason=read failed; particles will be sent without Ensemble Transfer Function"
                          << std::endl;
                std::cout << "[INFO] VIS_PARAM_DIR = " << EnvValueOrUnset( "VIS_PARAM_DIR" ) << std::endl;
                std::cout << "[INFO] PARTICLE_DIR  = " << EnvValueOrUnset( "PARTICLE_DIR" ) << std::endl;
                std::cout << "[INFO] Set default particle parameters." << std::endl;
                std::cout << "================================================================" << std::endl;

                SetFallbackParticleParameterIS(
                    *tmpParticleProperty,
                    *m_multi_volume_property_list,
                    static_cast<int>( m_particle_property->m_transfunc_array.size() )
                );
            }
            else if ( is_ensemble_request && !step_ensemble_transfer_function_available )
            {
                std::cerr << "[Server][RequestDataAt][EnsembleTF][WARN]"
                          << " timestep=" << timeStep
                          << " path=" << tfJsonPath
                          << " reason=ensemble transfer-function sections are missing or empty;"
                          << " particles will be sent without Ensemble Transfer Function"
                          << std::endl;
            }

            const ParticleHistoryUpdateResult history_result =
                UpdateParticlePropertyFromHistoryIS( timeStep, *tmpParticleProperty );
            transfer_function_history_available = history_result.succeeded;
            ensemble_history_available = history_result.ensemble_statistics_available;
            if ( !history_result.succeeded ||
                 ( is_ensemble_request && !ensemble_history_available ) )
            {
                std::cerr << "[Server][ParticleHistory][WARN]"
                          << " timestep=" << timeStep
                          << " path=" << history_result.file_path
                          << " reason=" << history_result.error_message;
                if ( is_ensemble_request )
                {
                    std::cerr << "; particles will be sent without Server Side MinMax and histogram";
                }
                std::cerr << std::endl;
            }
        }

        nlohmann::json transferFunctions = nlohmann::json::array();
        const int tfNumber = tmpParticleProperty->m_transfunc_array.size();
        const int tfResolution = 256;

        for (size_t i = 0; i < tfNumber; ++i)
        {
            nlohmann::json tf;

            // Color
            tf[Protocol::Key::ColorRangeMode] = static_cast<std::uint8_t>(tmpParticleProperty->m_transfunc_array[i].m_server_color_range_mode);
            tf[Protocol::Key::ColorUserRangeMin] = tmpParticleProperty->m_transfunc_array[i].userColorMinValue();
            tf[Protocol::Key::ColorUserRangeMax] = tmpParticleProperty->m_transfunc_array[i].userColorMaxValue();
            if ( transfer_function_history_available )
            {
                tf[Protocol::Key::ColorServerRangeMin] = tmpParticleProperty->m_transfunc_array[i].serverColorMinValue();
                tf[Protocol::Key::ColorServerRangeMax] = tmpParticleProperty->m_transfunc_array[i].serverColorMaxValue();
            }

            {
                nlohmann::json color_map_json = nlohmann::json::array();
                auto color_table = tmpParticleProperty->m_transfunc_array[i].colorMap().table();
                const std::uint8_t* cptr = color_table.pointer();

                for (int j = 0; j < tfResolution; ++j)
                {
                    color_map_json.push_back(
                        {
                            cptr[j * 3 + 0],
                            cptr[j * 3 + 1],
                            cptr[j * 3 + 2]
                        });
                }
                tf[Protocol::Key::ColorMap] = color_map_json;
            }

            if ( transfer_function_history_available )
            {
                nlohmann::json colorHistogramJson = nlohmann::json::array();
                const vismodule::UInt64* hist = tmpParticleProperty->m_transfunc_array[i].colorHistogram();

                for (int j = 0; j < tfResolution; ++j)
                {
                    colorHistogramJson.push_back(static_cast<int>(hist[j]));
                }
                tf[Protocol::Key::ColorHistogram] = colorHistogramJson;
            }

            // Opacity
            tf[Protocol::Key::OpacityRangeMode] = static_cast<std::uint8_t>(tmpParticleProperty->m_transfunc_array[i].m_server_opacity_range_mode);
            tf[Protocol::Key::OpacityUserRangeMin] = tmpParticleProperty->m_transfunc_array[i].userOpacityMinValue();
            tf[Protocol::Key::OpacityUserRangeMax] = tmpParticleProperty->m_transfunc_array[i].userOpacityMaxValue();
            if ( transfer_function_history_available )
            {
                tf[Protocol::Key::OpacityServerRangeMin] = tmpParticleProperty->m_transfunc_array[i].serverOpacityMinValue();
                tf[Protocol::Key::OpacityServerRangeMax] = tmpParticleProperty->m_transfunc_array[i].serverOpacityMaxValue();
            }

            if ( transfer_function_history_available )
            {
                nlohmann::json opacityHistogramJson = nlohmann::json::array();
                const vismodule::UInt64* hist = tmpParticleProperty->m_transfunc_array[i].opacityHistogram();

                for (int j = 0; j < tfResolution; ++j)
                {
                    opacityHistogramJson.push_back(static_cast<int>(hist[j]));
                }
                tf[Protocol::Key::OpacityHistogram] = opacityHistogramJson;
            }

            transferFunctions.push_back(tf);
        }

        nlohmann::json transferFunctionParameter;
        transferFunctionParameter[Protocol::Key::Data] = transferFunctions;
        msg[Protocol::Key::TransferFunctionParameter] = std::move(transferFunctionParameter);

        if ( m_server_mode == ServerMode::IS &&
             is_ensemble_request &&
             step_ensemble_transfer_function_available )
        {
            nlohmann::json ensembleStatisticsParameter =
                BuildEnsembleStatisticsParameter(
                    *tmpParticleProperty,
                    m_current_ensemble_statistic,
                    ensemble_history_available );
            ensembleStatisticsParameter.erase( std::string( Protocol::Key::Event ) );
            ensembleStatisticsParameter.erase( std::string( Protocol::Key::Statistic ) );
            msg[Protocol::Key::EnsembleTransferFunctionParameter] = std::move( ensembleStatisticsParameter );
        }

        if (m_server_mode == ServerMode::IS)
        {
            delete tmpParticleProperty->m_camera;
            delete tmpParticleProperty->m_transfunc_synthesizer;
            delete tmpParticleProperty;
        }

        m_u_web_sockets.publish(k_text_topic, msg.dump(), uWS::OpCode::TEXT);
    });
    worker.process();
    std::cout << "[Server][RequestDataAt] worker.process finished timestep=" << timeStep << std::endl;
}

void Server::receiveTimeStepControlParameter(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received)
{
    // std::cout << "[Server] time step control parameter" << std::endl;
    ws->publish(k_text_topic, received.dump(), uWS::OpCode::TEXT);
}

void Server::receiveGlyphParameter(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received)
{
    // std::cout << "[Server] glyph parameter" << std::endl;
    using namespace Protocol::Key;
    const auto applyId = received.find(ApplyId);
    const bool correlated = applyId != received.end();
    if (correlated && (!applyId->is_string() || applyId->get_ref<const std::string&>().empty())) return;
    const auto sendError = [&](const char* message)
    {
        const nlohmann::json response{
            {Event, Protocol::Events::GlyphParameter}, {ApplyId, *applyId}, {Status, false}, {Message, message}
        };
        ws->send(response.dump(), uWS::OpCode::TEXT);
    };
    const auto validInteger = [](const nlohmann::json& value, int min, int max)
    {
        return value.is_number_integer() && value.get<double>() >= min && value.get<double>() <= max;
    };

    // ApplyId 付きの要求は一時コピーに反映し、検証と IS ファイルの更新後に確定する。
    auto candidate = correlated ? *m_glyph_property : GlyphProperty{};
    auto& settings = correlated ? candidate : *m_glyph_property;
    const int count = correlated ? m_multi_volume_property_list->m_total_number_ingredients : 0;
    if (correlated)
    {
        if (!ws->getUserData()->state->isOperator) return sendError("Glyph settings require operator permission.");
        if (count < 3) return sendError("Glyph settings require an initialized dataset with at least three variables.");
        for (auto it = received.begin(); it != received.end(); ++it)
        {
            const auto& key = it.key();
            const auto& value = it.value();
            if (key == Event || key == ApplyId) continue;
            bool valid = false;
            if (key == Protocol::Key::Type || key == DistributionMode) valid = validInteger(value, 0, 2);
            else if (key == SizeMode || key == ColorDataMode) valid = validInteger(value, 0, 1);
            else if (key == Direction1 || key == Direction2 || key == Direction3)
                valid = validInteger(value, 0, count - 1);
            else if (key == NumberOfSamplePoints) valid = validInteger(value, 1, 10000000);
            else if (key == Seed) valid = validInteger(value, 0, 9999999);
            else if (key == Stride) valid = validInteger(value, 1, 99);
            else if (key == ScaleFactor && value.is_number())
            {
                const auto scale = value.get<double>();
                const auto cents = scale * 100;
                valid = std::isfinite(scale) && scale >= 0 && scale <= 99.99 &&
                    std::abs(cents - std::round(cents)) <= 1e-10;
            }
            else if (key == SizeVariables || key == ColorDataVariables)
            {
                valid = value.is_array() && !value.empty() && value.size() <= static_cast<size_t>(count) &&
                    std::all_of(value.begin(), value.end(), [&](const auto& index) { return validInteger(index, 0, count - 1); });
            }
            else if (key == ColorMap)
            {
                valid = value.is_array() && !value.empty() && value.size() % 3 == 0 &&
                    std::all_of(value.begin(), value.end(), [&](const auto& channel) { return validInteger(channel, 0, 255); });
            }
            if (!valid) return sendError("Invalid Glyph setting in Apply request.");
        }
    }
    if (received.contains(Protocol::Key::Type))
    {
        const int glyphTypeInt = received.at(Protocol::Key::Type).get<int>();
        const GlyphType glyphType = ConvertIntToGlyphType(glyphTypeInt);
        settings.m_glyph_type = glyphType;
    }

    if (received.contains(Protocol::Key::ScaleFactor))
    {
        settings.m_scale_factor = received.at(Protocol::Key::ScaleFactor).get<double>();
    }

    if (received.contains(Protocol::Key::Direction1))
    {
        const int dir = received.at(Protocol::Key::Direction1).get<int>();
        settings.m_direction_variable[0] = "q" + std::to_string(dir + 1);
    }

    if (received.contains(Protocol::Key::Direction2))
    {
        const int dir = received.at(Protocol::Key::Direction2).get<int>();
        settings.m_direction_variable[1] = "q" + std::to_string(dir + 1);
    }

    if (received.contains(Protocol::Key::Direction3))
    {
        const int dir = received.at(Protocol::Key::Direction3).get<int>();
        settings.m_direction_variable[2] = "q" + std::to_string(dir + 1);
    }

    if (received.contains(Protocol::Key::SizeMode))
    {
        const int sizeModeInt = received.at(Protocol::Key::SizeMode).get<int>();
        const DataDefines sizeMode = ConvertIntToDataDefines(sizeModeInt);
        settings.m_size_sampling_method = sizeMode;
    }
    if (received.contains(Protocol::Key::SizeVariables))
    {
        settings.m_size_variable.clear();

        const auto& arr = received.at(Protocol::Key::SizeVariables);
        settings.m_size_variable.resize(arr.size());

        for (size_t i = 0; i < arr.size(); ++i)
        {
            const int raw = arr.at(i).get<int>();
            settings.m_size_variable[i] = "q" + std::to_string(raw + 1);
        }
    }
    if (received.contains(Protocol::Key::DistributionMode))
    {
        const int distributionModeInt = received.at(Protocol::Key::DistributionMode).get<int>();
        const GlyphMode distributionMode = ConvertIntToGlyphMode(distributionModeInt);
        settings.m_distribution_mode = distributionMode;
    }
    if (received.contains(Protocol::Key::NumberOfSamplePoints))
    {
        settings.m_number_of_sampling_point = received.at(Protocol::Key::NumberOfSamplePoints).get<int>();
    }
    if (received.contains(Protocol::Key::Seed))
    {
        settings.m_seed = received.at(Protocol::Key::Seed).get<int>();
    }
    if (received.contains(Protocol::Key::Stride))
    {
        settings.m_stride = received.at(Protocol::Key::Stride).get<int>();
    }
    if (received.contains(Protocol::Key::ColorMap))
    {
        const auto& colorMap = received.at(Protocol::Key::ColorMap);
        if (!colorMap.is_array()) { return; }
        if ((colorMap.size() % 3) != 0) { return; }

        std::vector<int32_t> glyphColorMapTable;
        glyphColorMapTable.reserve(colorMap.size());

        for (size_t i = 0; i < colorMap.size(); i += 3)
        {
            glyphColorMapTable.push_back(colorMap.at(i).get<int32_t>());
            glyphColorMapTable.push_back(colorMap.at(i + 1).get<int32_t>());
            glyphColorMapTable.push_back(colorMap.at(i + 2).get<int32_t>());
        }
        settings.m_glyph_color_map_table = std::move(glyphColorMapTable);
    }
    if (received.contains(Protocol::Key::ColorDataMode))
    {
        const int colorDataModeInt = received.at(Protocol::Key::ColorDataMode).get<int>();
        const DataDefines colorDataMode = ConvertIntToDataDefines(colorDataModeInt);
        settings.m_color_data_sampling_method = colorDataMode;
    }
    if (received.contains(Protocol::Key::ColorDataVariables))
    {
        settings.m_color_data_variable.clear();

        const auto& arr = received.at(Protocol::Key::ColorDataVariables);
        settings.m_color_data_variable.resize(arr.size());

        for (size_t i = 0; i < arr.size(); ++i)
        {
            const int raw = arr.at(i).get<int>();
            settings.m_color_data_variable[i] = "q" + std::to_string(raw + 1);
        }
    }

    nlohmann::json response;
    if (correlated)
    {
        const auto validVariable = [&](const std::string& name)
        {
            try
            {
                const auto index = toVariableIndex(name);
                return index < count && name == "q" + std::to_string(index + 1);
            }
            catch (const std::invalid_argument&)
            {
                return false;
            }
        };
        const auto validVariables = [&](const auto& variables)
        {
            return !variables.empty() && variables.size() <= static_cast<size_t>(count) &&
                std::all_of(variables.begin(), variables.end(), validVariable);
        };
        const auto& dirs = settings.m_direction_variable;
        if (!std::all_of(std::begin(dirs), std::end(dirs), validVariable) ||
            dirs[0] == dirs[1] || dirs[0] == dirs[2] || dirs[1] == dirs[2])
            return sendError("Glyph directions must be three distinct dataset variables.");
        if (settings.m_size_sampling_method == DataDefines::VariableArray
                ? !validVariables(settings.m_size_variable) : received.contains(SizeVariables))
            return sendError("Size Variable Array requires valid dataset variables.");
        if (settings.m_color_data_sampling_method == DataDefines::VariableArray
                ? !validVariables(settings.m_color_data_variable) : received.contains(ColorDataVariables))
            return sendError("Color Variable Array requires valid dataset variables.");
        const bool uniform = settings.m_distribution_mode == GlyphMode::UniformDistribution;
        const bool everyNth = settings.m_distribution_mode == GlyphMode::EveryNthPoints;
        if (uniform ? (!(settings.m_number_of_sampling_point >= 1 && settings.m_number_of_sampling_point <= 10000000) ||
                       settings.m_seed < 0 || settings.m_seed > 9999999)
                    : (received.contains(NumberOfSamplePoints) || received.contains(Seed)))
            return sendError("Sample count and seed must be valid and are only used in Uniform mode.");
        if (everyNth ? (settings.m_stride < 1 || settings.m_stride > 99) : received.contains(Stride))
            return sendError("Stride must be between 1 and 99 and is only used in Every Nth Point mode.");

        try
        {
            response = {
                {Event, Protocol::Events::GlyphParameter}, {ApplyId, *applyId}, {Status, true},
                {Protocol::Key::GlyphParameter, glyphSnapshot(settings)}
            };
            if (m_server_mode == ServerMode::IS)
            {
                ParameterFileWriter ppw;
                ppw.getGlyphParameter(settings);
                ppw.writeGlyphParameterFile();
            }
        }
        catch (const std::exception& error)
        {
            return sendError(error.what());
        }
        *m_glyph_property = std::move(candidate);
    }

    if (m_server_mode == ServerMode::CS)
    {
        // WorkerにGlyphパラメータを送信する
        if (m_mpi_size > 1)
        {
            SendGlyphPropertySignal(*m_glyph_property);
        }
    }
    else if (!correlated) // m_server_mode == ServerMode::IS
    {
        // グリフパラメータをパラメータファイルに書き込む
        ParameterFileWriter ppw;
        ppw.getGlyphParameter(*m_glyph_property);
        ppw.writeGlyphParameterFile();
    }

    if (correlated)
    {
        auto broadcast = received;
        broadcast.erase(std::string(ApplyId));
        ws->publish(k_text_topic, broadcast.dump(), uWS::OpCode::TEXT);
        ws->send(response.dump(), uWS::OpCode::TEXT);
    }
    else
    {
        ws->publish(k_text_topic, received.dump(), uWS::OpCode::TEXT);
    }
}

// 対象オブジェクトの座標式、粒子数上限、ポリゴンの色または不透明度を更新し、要求 ID と適用値を要求元へ返す。
void Server::receiveObjectInfoUpdateRequest(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received)
{
    const auto& requestId = received[Protocol::Key::RequestId];
    if (!requestId.is_string() || requestId.get_ref<const std::string&>().empty()) return;

    nlohmann::json response{
        {Protocol::Key::Event, Protocol::Events::ObjectInfoParameter},
        {Protocol::Key::RequestId, requestId},
        {Protocol::Key::Status, false}
    };
    const auto sendError = [&](const char* message)
    {
        response[Protocol::Key::Message] = message;
        ws->send(response.dump(), uWS::OpCode::TEXT);
    };

    if (!ws->getUserData()->state->isOperator)
        return sendError("ObjectEditor controls are disabled for this client.");

    const auto patches = received.find(Protocol::Key::Objects);
    if (patches == received.end() || !patches->is_array() || patches->size() != 1 || !(*patches)[0].is_object())
        return sendError("Specify exactly one object setting update.");

    const auto& patch = (*patches)[0];
    const auto uuid = patch.find(Protocol::Key::UUID);
    const auto color = patch.find(Protocol::Key::PolygonColor);
    const auto opacity = patch.find(Protocol::Key::PolygonOpacity);
    const auto particleLimit = patch.find(Protocol::Key::ParticleLimit);
    const auto coordinateX = patch.find(Protocol::Key::CoordinateX);
    const auto coordinateY = patch.find(Protocol::Key::CoordinateY);
    const auto coordinateZ = patch.find(Protocol::Key::CoordinateZ);
    const bool updateCoordinates = coordinateX != patch.end() || coordinateY != patch.end() || coordinateZ != patch.end();
    if (updateCoordinates)
    {
        const auto validCoordinate = [&](nlohmann::json::const_iterator coordinate)
        {
            return coordinate != patch.end() && coordinate->is_string() &&
                coordinate->get_ref<const std::string&>().find('\0') == std::string::npos;
        };
        if (uuid == patch.end() || !uuid->is_string())
            return sendError("Specify an ObjectEditor UUID.");
        if (patch.size() != 4 || !validCoordinate(coordinateX) || !validCoordinate(coordinateY) || !validCoordinate(coordinateZ))
            return sendError("Specify three coordinate expressions as strings without null characters.");
        if (m_server_mode != ServerMode::CS)
            return sendError("Object coordinates can only be set in CS mode.");
    }
    else if (patch.size() != 2 || uuid == patch.end() || !uuid->is_string() ||
        (color == patch.end() && opacity == patch.end() && particleLimit == patch.end()))
        return sendError("Specify an ObjectEditor UUID and a particle limit, polygon color, or polygon opacity.");

    const bool updateOpacity = opacity != patch.end();
    const bool updateParticleLimit = particleLimit != patch.end();
    double normalizedOpacity = 0.0;
    if (updateParticleLimit)
    {
        constexpr int minimum = 1000;
        constexpr int maximum = 900000000;
        if (!particleLimit->is_number_integer() ||
            particleLimit->get<double>() < minimum || particleLimit->get<double>() > maximum)
            return sendError("Specify an integer particle limit from 1000 to 900000000.");
    }
    else if (updateOpacity)
    {
        if (!opacity->is_number())
            return sendError("Specify an opacity from 0 to 1 in increments of 0.01.");
        const double requested = opacity->get<double>();
        normalizedOpacity = std::round(requested * 100.0) / 100.0;
        if (!std::isfinite(requested) || requested < 0.0 || requested > 1.0 ||
            std::abs(requested - normalizedOpacity) > 1e-9)
            return sendError("Specify an opacity from 0 to 1 in increments of 0.01.");
    }
    else if (!updateCoordinates)
    {
        if (!color->is_array() || color->size() != 3)
            return sendError("Specify three RGB integers from 0 to 255.");
        for (const auto& component : *color)
        {
            if (!component.is_number_integer() || component.get<double>() < 0 || component.get<double>() > 255)
                return sendError("Specify RGB integers from 0 to 255.");
        }
    }

    const auto& objectUuid = uuid->get_ref<const std::string&>();
    auto target = std::find_if(m_objects->begin(), m_objects->end(),
        [&](const ObjectInfoExtractor::ObjectInfo& info) { return info.uuid == objectUuid; });
    if (target == m_objects->end())
        return sendError("No server object matches the specified UUID.");

    if (updateCoordinates || updateParticleLimit)
    {
        if (!ObjectInfoExtractor::isServerPointObject(target->format) ||
            (updateCoordinates && target->format != ObjectInfoExtractor::ClientServerPointObject))
            return sendError(updateCoordinates ? "Object coordinates can only be set for a CS Server Point Object." :
                                                 "Particle limit can only be set for a Server Point Object.");
        if (std::count_if(m_objects->begin(), m_objects->end(), [](const ObjectInfoExtractor::ObjectInfo& info) {
                return ObjectInfoExtractor::isServerPointObject(info.format);
            }) != 1)
            return sendError("The server has multiple Server Point Objects.");
    }

    if (updateCoordinates)
    {
        const auto& x = coordinateX->get_ref<const std::string&>();
        const auto& y = coordinateY->get_ref<const std::string&>();
        const auto& z = coordinateZ->get_ref<const std::string&>();
        const bool particleCoordinatesChanged = m_particle_property->m_x_synthesis != x ||
            m_particle_property->m_y_synthesis != y || m_particle_property->m_z_synthesis != z;
        if (particleCoordinatesChanged)
        {
            ParticleProperty candidate = *m_particle_property;
            candidate.m_x_synthesis = x;
            candidate.m_y_synthesis = y;
            candidate.m_z_synthesis = z;
            if (m_mpi_size > 1) SendParticlePropertySignal(candidate);
            m_particle_property->m_x_synthesis.swap(candidate.m_x_synthesis);
            m_particle_property->m_y_synthesis.swap(candidate.m_y_synthesis);
            m_particle_property->m_z_synthesis.swap(candidate.m_z_synthesis);
        }
        if (particleCoordinatesChanged || target->coordinateX != x || target->coordinateY != y || target->coordinateZ != z)
            target->needSameTimeStepReplace = true;
        target->tmpCoordinateX = target->coordinateX = x;
        target->tmpCoordinateY = target->coordinateY = y;
        target->tmpCoordinateZ = target->coordinateZ = z;
        response[Protocol::Key::CoordinateX] = target->coordinateX;
        response[Protocol::Key::CoordinateY] = target->coordinateY;
        response[Protocol::Key::CoordinateZ] = target->coordinateZ;
    }
    else if (updateParticleLimit)
    {
        const int setting = particleLimit->get<int>();
        if (target->particleLimit != setting || m_particle_property->m_particle_limit != setting)
        {
            try
            {
                ParticleProperty candidate = *m_particle_property;
                candidate.m_particle_limit = setting;
                refreshObjectParticleParameters(candidate);
                m_particle_property->m_particle_limit = candidate.m_particle_limit;
                m_particle_property->m_sampling_step = candidate.m_sampling_step;
                m_particle_property->m_subpixel_level = candidate.m_subpixel_level;
            }
            catch (const std::exception& error)
            {
                return sendError(error.what());
            }
            target->needSameTimeStepReplace = true;
        }
        target->particleLimit = target->tmpParticleLimit = m_particle_property->m_particle_limit;
        response[Protocol::Key::ParticleLimit] = target->particleLimit;
    }
    else
    {
        if (target->format != ObjectInfoExtractor::PolygonObjectKVSML &&
            target->format != ObjectInfoExtractor::PolygonObjectSTL)
            return sendError(updateOpacity ? "Object opacity can only be set for STL and KVSML polygon objects." :
                                            "Object color can only be set for STL and KVSML polygon objects.");

        if (updateOpacity)
        {
            target->polygonOpacity = target->tmpPolygonOpacity = static_cast<float>(normalizedOpacity);
            response[Protocol::Key::PolygonOpacity] = std::round(target->polygonOpacity * 100.0) / 100.0;
        }
        else
        {
            target->polygonColor = kvs::RGBColor((*color)[0].get<int>(), (*color)[1].get<int>(), (*color)[2].get<int>());
            target->tmpPolygonColor = target->polygonColor;
            response[Protocol::Key::PolygonColor] = {target->polygonColor.r(), target->polygonColor.g(), target->polygonColor.b()};
        }
        target->needSameTimeStepReplace = true;
    }

    response[Protocol::Key::Status] = true;
    response[Protocol::Key::UUID] = target->uuid;
    ws->send(response.dump(), uWS::OpCode::TEXT);

    const nlohmann::json update{
        {Protocol::Key::Event, Protocol::Events::ObjectInfoParameter},
        {Protocol::Key::Objects, *patches}
    };
    ws->publish(k_text_topic, update.dump(), uWS::OpCode::TEXT);
}

void Server::receiveObjectInfoParameter(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received)
{
    if (received.contains(Protocol::Key::RequestId))
        return receiveObjectInfoUpdateRequest(ws, received);

    // std::cout << "[Server] object info parameter" << std::endl;
    if (received.contains(Protocol::Key::ResultMinObjectCoords) &&
        received[Protocol::Key::ResultMinObjectCoords].is_array() &&
        received[Protocol::Key::ResultMinObjectCoords].size() == 3)
    {
        // m_result_min_object_coords = kvs::Vec3(
        //     received[Protocol::Key::ResultMinObjectCoords][0].get<float>(),
        //     received[Protocol::Key::ResultMinObjectCoords][1].get<float>(),
        //     received[Protocol::Key::ResultMinObjectCoords][2].get<float>() );
    }

    if (received.contains(Protocol::Key::ResultMaxObjectCoords) &&
        received[Protocol::Key::ResultMaxObjectCoords].is_array() &&
        received[Protocol::Key::ResultMaxObjectCoords].size() == 3)
    {
        // m_result_max_object_coords = kvs::Vec3(
        //     received[Protocol::Key::ResultMaxObjectCoords][0].get<float>(),
        //     received[Protocol::Key::ResultMaxObjectCoords][1].get<float>(),
        //     received[Protocol::Key::ResultMaxObjectCoords][2].get<float>() );
    }

    if (received.contains(Protocol::Key::Objects) && received[Protocol::Key::Objects].is_array())
    {
        for (const auto& patch : received[Protocol::Key::Objects])
        {
            if (!patch.contains(Protocol::Key::UUID) || !patch[Protocol::Key::UUID].is_string()) continue;
            const std::string uuid = patch[Protocol::Key::UUID].get<std::string>();

            auto it = std::find_if(m_objects->begin(), m_objects->end(),
                [&](const ObjectInfoExtractor::ObjectInfo& info)
            {
                return info.uuid == uuid;
            });

            if (it == m_objects->end()) continue;

            ObjectInfoExtractor::ObjectInfo& info = *it;
            // 全オブジェクト共通
            if (patch.contains(Protocol::Key::IsDisplay))          info.isDisplay = patch[Protocol::Key::IsDisplay].get<bool>();
            if (patch.contains(Protocol::Key::IsKeepInitial))      info.isKeepInitial = patch[Protocol::Key::IsKeepInitial].get<bool>();
            if (patch.contains(Protocol::Key::IsKeepFinal))        info.isKeepFinal = patch[Protocol::Key::IsKeepFinal].get<bool>();
            if (patch.contains(Protocol::Key::IsFocus))            info.isFocus = patch[Protocol::Key::IsFocus].get<bool>();

            // サーバポイントオブジェクト(ClientServer/In-Situ共通)
            if (patch.contains(Protocol::Key::ParticleLimit))
            {
                info.particleLimit = patch[Protocol::Key::ParticleLimit].get<int>();
                m_particle_property->m_particle_limit = info.particleLimit;
                info.needSameTimeStepReplace = true;
            }
            // if( patch.contains( Protocol::Key::ExtraOpacityFactor ) )
            // {
            //     info.extraOpacityFactor = patch[Protocol::Key::ExtraOpacityFactor].get<float>();
            //     m_particle_property->m_extra_opacity_factor = info.extraOpacityFactor;
            //     info.needSameTimeStepReplace = true;
            // }

            // サーバポイントオブジェクト(ClientServerのみ)
            if (patch.contains(Protocol::Key::CoordinateX))
            {
                info.coordinateX = patch[Protocol::Key::CoordinateX].get<std::string>();
                m_particle_property->m_x_synthesis = info.coordinateX;
                info.needSameTimeStepReplace = true;
            }
            if (patch.contains(Protocol::Key::CoordinateY))
            {
                info.coordinateY = patch[Protocol::Key::CoordinateY].get<std::string>();
                m_particle_property->m_y_synthesis = info.coordinateY;
                info.needSameTimeStepReplace = true;
            }
            if (patch.contains(Protocol::Key::CoordinateZ))
            {
                info.coordinateZ = patch[Protocol::Key::CoordinateZ].get<std::string>();
                m_particle_property->m_z_synthesis = info.coordinateZ;
                info.needSameTimeStepReplace = true;
            }

            // テスクチャ無しポリゴン(.stlのみ) // FIXME:KVSMLPolygonObjectは不透明度のみ操作できるようにしたほうがいいかもしれません。
            if (patch.contains(Protocol::Key::PolygonColor) &&
                patch[Protocol::Key::PolygonColor].is_array() &&
                patch[Protocol::Key::PolygonColor].size() == 3)
            {
                info.polygonColor = kvs::RGBColor(
                    patch[Protocol::Key::PolygonColor][0].get<int>(),
                    patch[Protocol::Key::PolygonColor][1].get<int>(),
                    patch[Protocol::Key::PolygonColor][2].get<int>());
                info.needSameTimeStepReplace = true;
            }
            if (patch.contains(Protocol::Key::PolygonOpacity))
            {
                info.polygonOpacity = patch[Protocol::Key::PolygonOpacity].get<float>();
                info.needSameTimeStepReplace = true;
            }
            if (patch.contains(Protocol::Key::NeedSameTimeStepReplace))
            {
                info.needSameTimeStepReplace = true;
            }
        }
    }

    refreshObjectParticleParameters(*m_particle_property);

    ws->publish( k_text_topic, received.dump(), uWS::OpCode::TEXT );
}

// オブジェクト設定の変更後、CS の粒子生成パラメータを再計算するか、IS のパラメータ JSON を保存する。
void Server::refreshObjectParticleParameters(ParticleProperty& particleProperty)
{
    if (m_server_mode == ServerMode::CS)
    {
        // Workerに粒子パラメータを送信する
        if (m_mpi_size > 1)
        {
            SendParticlePropertySignal(particleProperty);
        }

        // 粒子パラメータの再計算
        particleProperty.m_sampling_step = CalculateSamplingStep(*m_multi_volume_property_list) / particleProperty.m_extra_opacity_factor;
        particleProperty.m_subpixel_level = CalculateSubpixelLevel(particleProperty, *m_multi_volume_property_list, *particleProperty.m_camera);
    }
    else // m_server_mode == ServerMode::IS
    {
        // パラメータJSONに粒子パラメータを書き込む
        ParameterFileWriter ppw;
        ppw.writeTF2Json(particleProperty);
    }
}

void Server::receiveServerSideSameTimeStepReplace( uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received )
{
    if (received.contains(Protocol::Key::Objects) && received[Protocol::Key::Objects].is_array())
    {
        for (const auto& patch : received[Protocol::Key::Objects])
        {
            if (!patch.contains(Protocol::Key::UUID) || !patch[Protocol::Key::UUID].is_string()) continue;
            const std::string uuid = patch[Protocol::Key::UUID].get<std::string>();

            auto it = std::find_if(m_objects->begin(), m_objects->end(),
                                   [&](const ObjectInfoExtractor::ObjectInfo& info)
                                   {
                                       return info.uuid == uuid;
                                   });

            if (it == m_objects->end()) continue;

            ObjectInfoExtractor::ObjectInfo& info = *it;
            if (patch.contains(Protocol::Key::NeedSameTimeStepReplace))
            {
                info.needSameTimeStepReplace = true;
            }
        }
    }
}

void Server::receivePlotOverLineParameter(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received)
{
    // std::cout << "[Server] plot over line parameter" << std::endl;
    const auto applyId = received.find(Protocol::Key::ApplyId);
    const bool correlated = applyId != received.end();
    if (correlated && (!applyId->is_string() || applyId->get_ref<const std::string&>().empty())) return;
    // MCP の Apply 失敗は要求元だけに通知する。
    const auto sendError = [&](const char* message)
    {
        const nlohmann::json response{
            {Protocol::Key::Event, Protocol::Events::PlotOverLineParameter},
            {Protocol::Key::ApplyId, *applyId},
            {Protocol::Key::Status, false},
            {Protocol::Key::Message, message}
        };
        ws->send(response.dump(), uWS::OpCode::TEXT);
    };
    if (correlated && !ws->getUserData()->state->isOperator)
        return sendError("Plot Over Line controls are disabled for this client.");

    auto settings = *m_pol_property;
    if (received.contains(Protocol::Key::Enable))
    {
        settings.m_plot_flag = received.at(Protocol::Key::Enable).get<bool>();
    }
    if (received.contains(Protocol::Key::Resolution))
    {
        settings.m_sampling_size = received.at(Protocol::Key::Resolution).get<int>();
    }
    if (received.contains(Protocol::Key::Target))
    {
        const int target = received.at(Protocol::Key::Target).get<int>();
        settings.m_plot_variable = "q" + std::to_string(target + 1);
    }
    if (received.contains(Protocol::Key::StartCoords))
    {
        const auto& startCoords = received.at(Protocol::Key::StartCoords);
        if (startCoords.size() == 3)
        {
            const double x = startCoords.at(0).get<double>();
            const double y = startCoords.at(1).get<double>();
            const double z = startCoords.at(2).get<double>();

            std::cout << "StartCoords         : "
                << x << ", " << y << ", " << z << std::endl;

            settings.m_start_point[0] = x;
            settings.m_start_point[1] = y;
            settings.m_start_point[2] = z;
        }
    }
    if (received.contains(Protocol::Key::EndCoords))
    {
        const auto& endCoords = received.at(Protocol::Key::EndCoords);
        if (endCoords.size() == 3)
        {
            const double x = endCoords.at(0).get<double>();
            const double y = endCoords.at(1).get<double>();
            const double z = endCoords.at(2).get<double>();

            std::cout << "EndCoords           : "
                << x << ", " << y << ", " << z << std::endl;

            settings.m_end_point[0] = x;
            settings.m_end_point[1] = y;
            settings.m_end_point[2] = z;
        }
    }

    if (m_server_mode == ServerMode::CS)
    {
        // WorkerにPOLパラメータを送信する
        if (m_mpi_size > 1)
        {
            SendPlotOverLinePropertySignal(settings);
        }
    }
    else // m_server_mode == ServerMode::IS
    {
        // パラメータファイルにPOLパラメータを書き込む
        try
        {
            ParameterFileWriter ppw;
            ppw.getPlotOverLineParameter(settings);
            ppw.writePlotOverLineParameterFile();
        }
        catch (const std::exception&)
        {
            if (!correlated) throw;
            return sendError("Failed to write the Plot Over Line parameter file.");
        }
    }

    *m_pol_property = settings;
    if (!correlated)
    {
        ws->publish( k_text_topic, received.dump(), uWS::OpCode::TEXT );
        return;
    }

    auto response = received;
    if (received.contains(Protocol::Key::StartCoords)) response[Protocol::Key::StartCoords] = settings.m_start_point;
    if (received.contains(Protocol::Key::EndCoords)) response[Protocol::Key::EndCoords] = settings.m_end_point;
    response[Protocol::Key::Status] = true;
    ws->send(response.dump(), uWS::OpCode::TEXT);
    response.erase(std::string(Protocol::Key::ApplyId));
    ws->publish(k_text_topic, response.dump(), uWS::OpCode::TEXT);
}

void Server::receivePlotOverTimeParameter(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received)
{
    // std::cout << "[Server] plot over time parameter" << std::endl;

    const auto applyId = received.find(Protocol::Key::ApplyId);
    const bool correlated = applyId != received.end();
    if ( correlated && (!applyId->is_string() || applyId->get_ref<const std::string&>().empty()) ) return;
    // Apply に失敗した場合は要求元だけに理由を返す。
    const auto sendError = [&](const char* message)
    {
        if ( !correlated ) return;
        const nlohmann::json response{
            {Protocol::Key::Event, Protocol::Events::PlotOverTimeParameter},
            {Protocol::Key::ApplyId, *applyId},
            {Protocol::Key::Status, false},
            {Protocol::Key::Message, message}
        };
        ws->send(response.dump(), uWS::OpCode::TEXT);
    };
    if ( correlated && !ws->getUserData()->state->isOperator )
        return sendError("Plot Over Time controls are disabled for this client.");

    auto settings = *m_pot_property;
    if (received.contains(Protocol::Key::Enable))
    {
        const auto& enable = received.at(Protocol::Key::Enable);
        if ( !enable.is_boolean() ) return sendError("Plot Over Time Enable must be a boolean.");
        settings.m_plot_flag = enable.get<bool>();
    }

    if (received.contains(Protocol::Key::Coords))
    {
        const auto& coords = received.at(Protocol::Key::Coords);
        if ( !coords.is_array() || coords.size() != 3 )
            return sendError("Plot Over Time Coords must contain three numbers.");
        for ( int i = 0; i < 3; ++i )
        {
            if ( !coords[i].is_number() ) return sendError("Plot Over Time Coords must contain three numbers.");
            const double value = coords[i].get<double>();
            if ( !std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max() )
                return sendError("Plot Over Time coordinates must be finite and representable as floats.");
            settings.m_target_point[i] = static_cast<float>(value);
        }
    }

    if (m_server_mode == ServerMode::IS)
    {
        // パラメータファイルにPOTパラメータを書き込む
        try
        {
            ParameterFileWriter ppw;
            ppw.getPlotOverTimeParameter(settings);
            ppw.writePlotOverTimeParameterFile();
        }
        catch (const std::exception& error)
        {
            std::cerr << "Failed to write Plot Over Time parameters: " << error.what() << std::endl;
            return sendError("Failed to write the Plot Over Time parameter file.");
        }
    }
    *m_pot_property = settings;

    if (received.contains(Protocol::Key::Coords))
        std::cout << "Plot Over Time Coords : " << settings.m_target_point[0] << ", "
                  << settings.m_target_point[1] << ", " << settings.m_target_point[2] << std::endl;

    nlohmann::json response;
    if ( m_server_mode == ServerMode::CS )
    {
        // Apply only stores settings. Comparing with the actual cached observation
        // (not the presence of Coords) decides reuse on the next time update.
        response = potSnapshot();
    }
    else
    {
        response[Protocol::Key::Event] = Protocol::Events::PlotOverTimeParameter;
        response[Protocol::Key::Enable] = settings.m_plot_flag;
        response[Protocol::Key::Coords] = settings.m_target_point;
    }

    response[Protocol::Key::Status] = true;
    if ( m_server_mode == ServerMode::IS ) ws->publish( k_text_topic, response.dump(), uWS::OpCode::TEXT );
    if ( correlated ) response[Protocol::Key::ApplyId] = *applyId;
    if ( m_server_mode == ServerMode::CS ) sendPOTMessage( response );
    else if ( correlated ) ws->send( response.dump(), uWS::OpCode::TEXT );
}

void Server::receiveTransferFunctionParameter(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received)
{
    // resize
    if (received.contains("TFNumber"))
    {
        const int n = received["TFNumber"].get<int>();
        m_particle_property->m_transfunc_array.resize(n);
    }

    // synthesizer
    if (received.contains(Protocol::Key::ColorSynthesizer))
    {
        auto synthesizer = received.value(Protocol::Key::ColorSynthesizer, "C1");
        m_particle_property->m_color_transfer_function_synthesis = synthesizer;
    }

    if (received.contains(Protocol::Key::OpacitySynthesizer))
    {
        auto synthesizer = received.value(Protocol::Key::OpacitySynthesizer, "O1");
        m_particle_property->m_opacity_transfer_function_synthesis = synthesizer;
    }

    if (!received.contains(Protocol::Key::Data) || !received[Protocol::Key::Data].is_array())
    {
        return;
    }

    for (const auto& patch : received[Protocol::Key::Data])
    {
        if (!patch.is_object()) continue;
        if (!patch.contains("Index")) continue;

        const int idx = patch["Index"].get<int>();
        if (idx < 0 || idx >= (int)m_particle_property->m_transfunc_array.size()) continue;

        auto& tf = m_particle_property->m_transfunc_array[idx];

        bool color_range_changed = false;
        bool opacity_range_changed = false;
        bool color_map_changed = false;
        bool opacity_map_changed = false;

        // Color
        if (patch.contains(Protocol::Key::ColorVariable))
        {
            tf.m_color_variable = patch[Protocol::Key::ColorVariable].get<std::string>();
        }

        if (patch.contains(Protocol::Key::ColorRangeMode))
        {
            tf.m_server_color_range_mode = static_cast<NamedTransferFunction::ServerRangeMode>(patch[Protocol::Key::ColorRangeMode].get<int>());
            color_range_changed = true;
        }

        if (patch.contains(Protocol::Key::ColorUserRangeMin))
        {
            tf.m_user_color_variable_min = patch[Protocol::Key::ColorUserRangeMin].get<double>(); color_range_changed = true;
        }

        if (patch.contains(Protocol::Key::ColorUserRangeMax))
        {
            tf.m_user_color_variable_max = patch[Protocol::Key::ColorUserRangeMax].get<double>(); color_range_changed = true;
        }

        if (patch.contains(Protocol::Key::ColorServerRangeMin))
        {
            tf.m_server_color_variable_min = patch[Protocol::Key::ColorServerRangeMin].get<double>(); color_range_changed = true;
        }

        if (patch.contains(Protocol::Key::ColorServerRangeMax))
        {
            tf.m_server_color_variable_max = patch[Protocol::Key::ColorServerRangeMax].get<double>(); color_range_changed = true;
        }

        // ColorMap
        if (patch.contains(Protocol::Key::ColorMap) && patch[Protocol::Key::ColorMap].is_array())
        {
            std::vector<vismodule::UInt8> c_table;
            c_table.reserve(256 * 3);

            for (const auto& rgbArr : patch[Protocol::Key::ColorMap])
            {
                if (rgbArr.is_array() && rgbArr.size() == 3)
                {
                    c_table.push_back((vismodule::UInt8)rgbArr[0].get<int>());
                    c_table.push_back((vismodule::UInt8)rgbArr[1].get<int>());
                    c_table.push_back((vismodule::UInt8)rgbArr[2].get<int>());
                }
            }

            vismodule::ValueArray<vismodule::UInt8> cc_table(c_table);
            vismodule::ColorMap color_map(cc_table);

            // range apply
            switch (tf.m_server_color_range_mode)
            {
            case NamedTransferFunction::ServerRangeMode::UserRange:
                color_map.setRange(tf.m_user_color_variable_min, tf.m_user_color_variable_max);
                break;
            case NamedTransferFunction::ServerRangeMode::ServerSide:
                color_map.setRange(tf.m_server_color_variable_min, tf.m_server_color_variable_max);
                break;
            default:
                break;
            }

            tf.setColorMap(color_map);
            color_map_changed = true;
        }

        // rangeのみ変更した場合でもsetRangeを行う
        if (color_range_changed && !color_map_changed)
        {
            auto color_map = tf.colorMap();

            switch (tf.m_server_color_range_mode)
            {
            case NamedTransferFunction::ServerRangeMode::UserRange:
                color_map.setRange(tf.m_user_color_variable_min, tf.m_user_color_variable_max);
                break;
            case NamedTransferFunction::ServerRangeMode::ServerSide:
                color_map.setRange(tf.m_server_color_variable_min, tf.m_server_color_variable_max);
                break;
            default:
                break;
            }

            tf.setColorMap(color_map);
        }

        // Opacity
        if (patch.contains(Protocol::Key::OpacityVariable))
        {
            tf.m_opacity_variable = patch[Protocol::Key::OpacityVariable].get<std::string>();
        }

        if (patch.contains(Protocol::Key::OpacityRangeMode))
        {
            tf.m_server_opacity_range_mode =
                static_cast<NamedTransferFunction::ServerRangeMode>(
                    patch[Protocol::Key::OpacityRangeMode].get<int>());
            opacity_range_changed = true;
        }

        if (patch.contains(Protocol::Key::OpacityUserRangeMin))
        {
            tf.m_user_opacity_variable_min = patch[Protocol::Key::OpacityUserRangeMin].get<double>(); opacity_range_changed = true;
        }

        if (patch.contains(Protocol::Key::OpacityUserRangeMax))
        {
            tf.m_user_opacity_variable_max = patch[Protocol::Key::OpacityUserRangeMax].get<double>(); opacity_range_changed = true;
        }

        if (patch.contains(Protocol::Key::OpacityServerRangeMin))
        {
            tf.m_server_opacity_variable_min = patch[Protocol::Key::OpacityServerRangeMin].get<double>(); opacity_range_changed = true;
        }

        if (patch.contains(Protocol::Key::OpacityServerRangeMax))
        {
            tf.m_server_opacity_variable_max = patch[Protocol::Key::OpacityServerRangeMax].get<double>(); opacity_range_changed = true;
        }

        // OpacityMap
        if (patch.contains(Protocol::Key::OpacityMap) && patch[Protocol::Key::OpacityMap].is_array())
        {
            std::vector<float> o_table;
            o_table.reserve(256);

            for (const auto& v : patch[Protocol::Key::OpacityMap])
            {
                o_table.push_back(v.get<float>());
            }

            vismodule::ValueArray<float> oo_table(o_table);
            vismodule::OpacityMap opacity_map(oo_table);

            // range apply
            switch (tf.m_server_opacity_range_mode)
            {
            case NamedTransferFunction::ServerRangeMode::UserRange:
                opacity_map.setRange(tf.m_user_opacity_variable_min, tf.m_user_opacity_variable_max);
                break;
            case NamedTransferFunction::ServerRangeMode::ServerSide:
                opacity_map.setRange(tf.m_server_opacity_variable_min, tf.m_server_opacity_variable_max);
                break;
            default:
                break;
            }

            tf.setOpacityMap(opacity_map);
            opacity_map_changed = true;
        }

        // rangeのみ変更した場合でもsetRangeを行う
        if (opacity_range_changed && !opacity_map_changed)
        {
            auto opacity_map = tf.opacityMap();

            switch (tf.m_server_opacity_range_mode)
            {
            case NamedTransferFunction::ServerRangeMode::UserRange:
                opacity_map.setRange(tf.m_user_opacity_variable_min, tf.m_user_opacity_variable_max);
                break;
            case NamedTransferFunction::ServerRangeMode::ServerSide:
                opacity_map.setRange(tf.m_server_opacity_variable_min, tf.m_server_opacity_variable_max);
                break;
            default:
                break;
            }

            tf.setOpacityMap(opacity_map);
        }
    }

    m_particle_property->UpdateTransferFunctionSynthesizer();

    if (m_server_mode == ServerMode::CS)
    {
        // Workerに粒子パラメータを送信する
        if (m_mpi_size > 1)
        {
            SendParticlePropertySignal(*m_particle_property);
        }
        
        // 粒子パラメータの再計算
        m_particle_property->m_sampling_step = CalculateSamplingStep(*m_multi_volume_property_list) / m_particle_property->m_extra_opacity_factor;
        m_particle_property->m_subpixel_level = CalculateSubpixelLevel(*m_particle_property, *m_multi_volume_property_list, *m_particle_property->m_camera);
    }
    else // m_server_mode == ServerMode::IS
    {
        // パラメータJSONに粒子パラメータを書き込む
        ParameterFileWriter ppw;
        ppw.writeTF2Json(*m_particle_property);
    }

    ws->publish( k_text_topic, received.dump(), uWS::OpCode::TEXT );
}

void Server::receiveEnsembleStatisticsParameter(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received)
{
    if ( m_server_mode != ServerMode::IS )
    {
        std::cout << "[Server] EnsembleStatisticsParameter is ignored because server mode is not IS." << std::endl;
        ws->publish( k_text_topic, received.dump(), uWS::OpCode::TEXT );
        return;
    }

    if ( received.contains( Protocol::Key::Statistic ) && received.at( Protocol::Key::Statistic ).is_string() )
    {
        const std::string statistic =
            NormalizeStatisticName( received.at( Protocol::Key::Statistic ).get<std::string>() );
        // "member:N" は N 番目のアンサンブルメンバーの粒子を指す。
        const bool is_member = IsEnsembleMemberStatistic( statistic );
        if ( statistic == "mean" || statistic == "variance" || statistic == "cv" || is_member )
        {
            m_current_ensemble_statistic = statistic;
        }
        else
        {
            std::cout << "[Server][EnsembleStatisticsParameter] keep current statistic. unknown statistic="
                      << statistic << std::endl;
        }
    }

    // 常用対数モード。平均と分散をまとめて log10 にする実装(ApplyLog10ToMeanVariance)なので、
    // 統計量ごとの Data ではなく root レベルで受ける。
    // 設定した値は末尾の ParameterFileWriter が default.json の
    // settings.ensemble.log_scale_statistics へ書き出し、次ステップで IS 側が読んで対数化する。
    if ( received.contains( Protocol::Key::LogScaleStatistics ) &&
         received.at( Protocol::Key::LogScaleStatistics ).is_boolean() )
    {
        m_particle_property->m_log_scale_statistics =
            received.at( Protocol::Key::LogScaleStatistics ).get<bool>();
        std::cout << "[Server][EnsembleStatisticsParameter] log_scale_statistics="
                  << m_particle_property->m_log_scale_statistics << std::endl;
    }

    // メンバー粒子出力の ON/OFF。全メンバー一括の設定なので root レベルで受ける。
    // 設定した値は末尾の ParameterFileWriter が default.json の
    // settings.ensemble.member_output へ書き出し、次ステップで IS 側が読んで反映する。
    // 全ランクへの配布は ParticleProperty の pack/unpack(2ca0af02) 経由。
    if ( received.contains( Protocol::Key::MemberOutput ) &&
         received.at( Protocol::Key::MemberOutput ).is_boolean() )
    {
        m_particle_property->m_member_output_enabled =
            received.at( Protocol::Key::MemberOutput ).get<bool>();
        std::cout << "[Server][EnsembleStatisticsParameter] member_output="
                  << m_particle_property->m_member_output_enabled << std::endl;
    }

    if ( received.contains( Protocol::Key::Data ) && received.at( Protocol::Key::Data ).is_array() )
    {
        for ( const auto& patch : received.at( Protocol::Key::Data ) )
        {
            if ( !patch.is_object() ) continue;
            if ( !patch.contains( Protocol::Key::Statistic ) || !patch.at( Protocol::Key::Statistic ).is_string() ) continue;

            auto* transfer_functions = StatisticTransferFunctionArray(
                *m_particle_property,
                patch.at( Protocol::Key::Statistic ).get<std::string>() );
            if ( transfer_functions == nullptr ) continue;

            if ( transfer_functions->empty() )
            {
                transfer_functions->resize( 1 );
            }

            ApplyTransferFunctionPatch( transfer_functions->at( 0 ), patch );
        }
    }

    ParameterFileWriter ppw;
    ppw.writeTF2Json( *m_particle_property );

    nlohmann::json published = received;
    if ( m_current_ensemble_statistic == "variance" ) published[Protocol::Key::Statistic] = "variance";
    else if ( m_current_ensemble_statistic == "cv" ) published[Protocol::Key::Statistic] = "cv";
    else published[Protocol::Key::Statistic] = "average";
    ws->publish( k_text_topic, published.dump(), uWS::OpCode::TEXT );
}

void Server::receiveRepetitionLevelParameter(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received)
{
    if ( m_server_mode != ServerMode::IS )
    {
        std::cout << "[Server] RepetitionLevelParameter is ignored because server mode is not IS." << std::endl;
        return;
    }

    if ( !received.contains( Protocol::Key::RepeatLevel ) ||
         !received.at( Protocol::Key::RepeatLevel ).is_number_integer() )
    {
        std::cout << "[Server] RepetitionLevelParameter has no RepeatLevel." << std::endl;
        return;
    }

    const int raw_repeat_level = received.at( Protocol::Key::RepeatLevel ).get<int>();
    m_particle_property->m_repeat_level = static_cast<size_t>( std::clamp( raw_repeat_level, 1, 1024 ) );

    ParameterFileWriter ppw;
    ppw.writeTF2Json( *m_particle_property );

    nlohmann::json repetitionLevelParameter = received;
    repetitionLevelParameter[Protocol::Key::RepeatLevel] = static_cast<int>(m_particle_property->m_repeat_level);
    ws->publish( k_text_topic, repetitionLevelParameter.dump(), uWS::OpCode::TEXT );
}

void Server::fileList(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received)
{
    std::string dir = received.value("path", ".");
    int page = received.value("page", 1);
    int per_page = received.value("per_page", 20);

    nlohmann::json resp;
    resp["files"] = nlohmann::json::array();

    std::filesystem::path current(dir);

    // 親フォルダ ".." を追加
    if (current.has_parent_path() && current != current.root_path())
    {
        nlohmann::json parent;
        parent["name"] = "..";
        parent["type"] = "dir";
        parent["is_parent"] = true;
        resp["files"].push_back(parent);
    }

    std::vector<std::filesystem::directory_entry> entries;
    std::error_code ec;

    for (auto& entry : std::filesystem::directory_iterator(current, ec))
    {
        if (ec) continue;

        std::string name = toUtf8(entry.path().filename());
        if (!name.empty() && name[0] == '.') continue; // 隠しファイルスキップ

        entries.push_back(entry);
    }

    // 名前順ソート
    std::sort(entries.begin(), entries.end(), [this](auto& a, auto& b)
    {
        return toUtf8(a.path().filename()) < toUtf8(b.path().filename());
    });

    int start = (page - 1) * per_page;
    int end = std::min((int)entries.size(), start + per_page);

    for (int i = start; i < end; ++i)
    {
        auto& e = entries[i];
        nlohmann::json item;
        item["name"] = toUtf8(e.path().filename());
        item["type"] = e.is_directory() ? "dir" : "file";
        resp["files"].push_back(item);
    }

    resp["has_next"] = (end < (int)entries.size());
    resp["path"] = dir;

    ws->send(resp.dump(), uWS::OpCode::TEXT);
}

void Server::selectedFile(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received)
{
    // std::cout << "[Server] selected file" << std::endl;
    std::string file = received[Protocol::Key::File];
    std::string uuid = received[Protocol::Key::UUID];

    const auto requestIdField = received.find(Protocol::Key::RequestId);
    const std::string requestId = requestIdField != received.end() && requestIdField->is_string()
        ? requestIdField->get<std::string>() : std::string{};
    const bool fromMcp = !requestId.empty();
    const auto sendLoadError = [&](const char* message)
    {
        nlohmann::json response;
        response[Protocol::Key::Event] = Protocol::Events::SelectedFile;
        response[Protocol::Key::RequestId] = requestId;
        response[Protocol::Key::Status] = false;
        response[Protocol::Key::Message] = message;
        ws->send(response.dump(), uWS::OpCode::TEXT);
    };

    if (fromMcp && !ws->getUserData()->state->isOperator)
    {
        sendLoadError("ObjectEditor controls are disabled for this client.");
        return;
    }

    std::optional<ObjectInfoExtractor::ObjectInfo> objectInfoOpt;
    if (fromMcp)
    {
        try
        {
            std::filesystem::path path(file);
            if (!path.is_absolute())
            {
                sendLoadError("Specify an absolute path on the PBVR server.");
                return;
            }
            if (!std::filesystem::is_regular_file(path))
            {
                sendLoadError("The specified object path is not a regular file on the PBVR server.");
                return;
            }
            // 登録情報と描画時に使うパスをサーバの区切り文字に統一する。
            ObjectInfoExtractor oie(path.make_preferred().string());
            objectInfoOpt = oie.extractFromLocalFile(true);
        }
        catch (const std::exception&)
        {
            sendLoadError("Failed to read the object file or its time series on the PBVR server.");
            return;
        }
        if (!objectInfoOpt)
        {
            sendLoadError("Failed to read the object file or its time series on the PBVR server.");
            return;
        }
    }
    else
    {
        ObjectInfoExtractor oie(file);
        objectInfoOpt = oie.extractFromLocalFile();
    }

    if (objectInfoOpt)
    {
        bool alreadyRegistered = false;
        if (fromMcp)
        {
            const auto existing = std::find_if(m_objects->begin(), m_objects->end(),
                [&](const ObjectInfoExtractor::ObjectInfo& info)
                {
                    std::error_code error;
                    return info.name == objectInfoOpt->name && info.extension == objectInfoOpt->extension &&
                           info.format == objectInfoOpt->format &&
                           std::filesystem::equivalent(info.directory, objectInfoOpt->directory, error);
                });
            if (existing != m_objects->end())
            {
                objectInfoOpt = *existing;
                // 既存行を受け取るクライアントには、適用済みの値を編集欄の初期値として返す。
                objectInfoOpt->tmpIsDisplay = existing->isDisplay;
                objectInfoOpt->tmpIsKeepInitial = existing->isKeepInitial;
                objectInfoOpt->tmpIsKeepFinal = existing->isKeepFinal;
                objectInfoOpt->tmpIsFocus = existing->isFocus;
                objectInfoOpt->tmpParticleLimit = existing->particleLimit;
                objectInfoOpt->tmpCoordinateX = existing->coordinateX;
                objectInfoOpt->tmpCoordinateY = existing->coordinateY;
                objectInfoOpt->tmpCoordinateZ = existing->coordinateZ;
                objectInfoOpt->tmpPolygonColor = existing->polygonColor;
                objectInfoOpt->polygonOpacity = objectInfoOpt->tmpPolygonOpacity = existing->polygonOpacity;
                alreadyRegistered = true;
            }
        }
        if (!alreadyRegistered)
        {
            objectInfoOpt->uuid = uuid;
            m_objects->push_back(*objectInfoOpt);
        }

        nlohmann::json msg;
        msg[Protocol::Key::Event] = Protocol::Events::SelectedFile;
        if (fromMcp) msg[Protocol::Key::RequestId] = requestId;
        // 全オブジェクト共通
        msg[Protocol::Key::UUID] = objectInfoOpt->uuid;
        msg[Protocol::Key::TmpIsDisplay] = objectInfoOpt->tmpIsDisplay;
        msg[Protocol::Key::IsDisplay] = objectInfoOpt->isDisplay;
        msg[Protocol::Key::TmpIsKeepInitial] = objectInfoOpt->tmpIsKeepInitial;
        msg[Protocol::Key::IsKeepInitial] = objectInfoOpt->isKeepInitial;
        msg[Protocol::Key::TmpIsKeepFinal] = objectInfoOpt->tmpIsKeepFinal;
        msg[Protocol::Key::IsKeepFinal] = objectInfoOpt->isKeepFinal;

        msg[Protocol::Key::Name] = objectInfoOpt->name;
        msg[Protocol::Key::Extension] = objectInfoOpt->extension;
        msg[Protocol::Key::Directory] = objectInfoOpt->directory;
        msg[Protocol::Key::Format] = objectInfoOpt->format;
        msg[Protocol::Key::TimeStep] = objectInfoOpt->timeStep;
        msg[Protocol::Key::TmpIsFocus] = objectInfoOpt->tmpIsFocus;
        msg[Protocol::Key::IsFocus] = objectInfoOpt->isFocus;
        msg[Protocol::Key::MinObjectCoord] = { objectInfoOpt->minObjectCoord.x(), objectInfoOpt->minObjectCoord.y(), objectInfoOpt->minObjectCoord.z() };
        msg[Protocol::Key::MaxObjectCoord] = { objectInfoOpt->maxObjectCoord.x(), objectInfoOpt->maxObjectCoord.y(), objectInfoOpt->maxObjectCoord.z() };
        msg[Protocol::Key::MinExternalCoord] = { objectInfoOpt->minExternalCoord.x(), objectInfoOpt->minExternalCoord.y(), objectInfoOpt->minExternalCoord.z() };
        msg[Protocol::Key::MaxExternalCoord] = { objectInfoOpt->maxExternalCoord.x(), objectInfoOpt->maxExternalCoord.y(), objectInfoOpt->maxExternalCoord.z() };

        // サーバポイントオブジェクト(ClientServer/In-Situ共通)
        msg[Protocol::Key::TmpParticleLimit] = objectInfoOpt->tmpParticleLimit;
        msg[Protocol::Key::ParticleLimit] = objectInfoOpt->particleLimit;
        // msg[Protocol::Key::TmpExtraOpacityFactor] = objectInfoOpt->tmpExtraOpacityFactor;
        // msg[Protocol::Key::ExtraOpacityFactor]    = objectInfoOpt->extraOpacityFactor;

        // サーバポイントオブジェクト(ClientServerのみ)
        msg[Protocol::Key::NumberOfVector] = objectInfoOpt->numberOfVector;
        msg[Protocol::Key::NumberOfElements] = objectInfoOpt->numberOfElements;
        msg[Protocol::Key::NumberOfSubvolume] = objectInfoOpt->numberOfSubvolume;
        msg[Protocol::Key::NumberOfNodes] = objectInfoOpt->numberOfNodes;
        msg[Protocol::Key::ElementType] = objectInfoOpt->elementType;
        msg[Protocol::Key::FileType] = objectInfoOpt->fileType;
        msg[Protocol::Key::StepNumber] = objectInfoOpt->stepNumber;
        msg[Protocol::Key::TmpCoordinateX] = objectInfoOpt->tmpCoordinateX;
        msg[Protocol::Key::CoordinateX] = objectInfoOpt->coordinateX;
        msg[Protocol::Key::TmpCoordinateY] = objectInfoOpt->tmpCoordinateY;
        msg[Protocol::Key::CoordinateY] = objectInfoOpt->coordinateY;
        msg[Protocol::Key::TmpCoordinateZ] = objectInfoOpt->tmpCoordinateZ;
        msg[Protocol::Key::CoordinateZ] = objectInfoOpt->coordinateZ;
        msg[Protocol::Key::IsExport] = objectInfoOpt->isExport;

        // テスクチャ無しポリゴン(.stlのみ) // FIXME:KVSMLPolygonObjectは不透明度のみ操作できるようにしたほうがいいかもしれません。
        msg[Protocol::Key::TmpPolygonColor] = { objectInfoOpt->tmpPolygonColor.red(), objectInfoOpt->tmpPolygonColor.green(), objectInfoOpt->tmpPolygonColor.blue() };
        msg[Protocol::Key::PolygonColor] = { objectInfoOpt->polygonColor.red(), objectInfoOpt->polygonColor.green(), objectInfoOpt->polygonColor.blue() };
        msg[Protocol::Key::TmpPolygonOpacity] = objectInfoOpt->tmpPolygonOpacity;
        msg[Protocol::Key::PolygonOpacity] = objectInfoOpt->polygonOpacity;

        if (alreadyRegistered) ws->send(msg.dump(), uWS::OpCode::TEXT);
        else m_u_web_sockets.publish(k_text_topic, msg.dump(), uWS::OpCode::TEXT);
    }
}

// UUID の登録を削除して購読中の PBVR クライアントに通知し、要求 ID がある場合は要求元の PBVR クライアントへ結果を返す。
void Server::receiveObjectDelete(uWS::WebSocket<false, true, PerSocket>* ws, const nlohmann::json& received)
{
    // std::cout << "[Server] object delete" << std::endl;
    const auto requestId = received.find(Protocol::Key::RequestId);
    const bool correlated = requestId != received.end();
    if (correlated && (!requestId->is_string() || requestId->get_ref<const std::string&>().empty())) return;

    const auto target = received.find(Protocol::Key::UUID);
    const std::string uuid = target != received.end() && target->is_string() ? target->get<std::string>() : std::string{};
    const auto sendError = [&](const char* message)
    {
        if (!correlated) return;
        const nlohmann::json response{
            {Protocol::Key::Event, Protocol::Events::ObjectDelete},
            {Protocol::Key::RequestId, *requestId},
            {Protocol::Key::UUID, uuid},
            {Protocol::Key::Status, false},
            {Protocol::Key::Message, message}
        };
        ws->send(response.dump(), uWS::OpCode::TEXT);
    };
    if (uuid.empty()) return sendError("Specify an ObjectEditor UUID.");
    if (correlated && !ws->getUserData()->state->isOperator)
        return sendError("ObjectEditor controls are disabled for this client.");

    // --- authoritative delete ---
    auto it = std::find_if(m_objects->begin(), m_objects->end(),
        [&](const ObjectInfoExtractor::ObjectInfo& info)
    {
        return info.uuid == uuid;
    });

    if (it == m_objects->end()) return sendError("No server object has the specified UUID.");

    auto focus = m_objects->end();
    const auto focusUuid = received.find(Protocol::Key::FocusUUID);
    if (correlated && focusUuid != received.end())
    {
        if (!focusUuid->is_string() || focusUuid->get_ref<const std::string&>().empty())
            return sendError("Specify a nonempty replacement Focus UUID.");
        focus = std::find_if(m_objects->begin(), m_objects->end(),
            [&](const ObjectInfoExtractor::ObjectInfo& info)
        {
            return info.uuid == focusUuid->get_ref<const std::string&>();
        });
        if (focus == m_objects->end() || focus == it)
            return sendError("The replacement Focus object is no longer available.");
    }

    if ( it->format == ObjectInfoExtractor::Format::ClientServerPointObject && it->uuid == m_pot_dataset_id )
    {
        m_pot_dataset_id.clear();
        m_pot_observation = nullptr;
        m_pot_samples = nlohmann::json::array();
        m_pot_state = "idle";
        SetDefaultPOTParameter(*m_pot_property);
        sendPOTMessage(potSnapshot());
    }
    
    nlohmann::json msg;
    msg[Protocol::Key::Event] = Protocol::Events::ObjectDelete;
    msg[Protocol::Key::UUID] = uuid;
    if (focus != m_objects->end())
    {
        focus->isFocus = true;
        focus->tmpIsFocus = true;
        msg[Protocol::Key::FocusUUID] = focus->uuid;
    }
    ServerObjectUtils::DestroyObject( *it );
    m_objects->erase(it);

    if (!correlated)
    {
        ws->publish(k_text_topic, msg.dump(), uWS::OpCode::TEXT);
        return;
    }

    msg[Protocol::Key::Deleted] = true;
    auto response = msg;
    response[Protocol::Key::RequestId] = *requestId;
    response[Protocol::Key::Status] = true;
    ws->send(response.dump(), uWS::OpCode::TEXT);
    // 要求元でも応答が期限切れだった場合に削除通知を反映できるようにする。
    m_u_web_sockets.publish(k_text_topic, msg.dump(), uWS::OpCode::TEXT);
}

bool Server::assignOperator(int oldOperatorID, int newOperatorID,
                            uWS::WebSocket<false, true, PerSocket>* sender, const nlohmann::json& requestId)
{
    std::shared_ptr<ClientState> oldClient = nullptr;
    std::shared_ptr<ClientState> newClient = nullptr;

    for (auto& [uuid, client] : m_clients)
    {
        if (client->userID == oldOperatorID)
        {
            oldClient = client;
        }
        else if (client->userID == newOperatorID && client->text_ws)
        {
            newClient = client;
        }
    }

    if (!oldClient || !newClient)
    {
        std::cout << "[Server] Operator transfer failed: " << "oldOperatorID=" << oldOperatorID << ", newOperatorID=" << newOperatorID << " not found." << std::endl;
        return false;
    }

    newClient->isOperator = true;
    oldClient->isOperator = false;

    nlohmann::json msg;
    msg[Protocol::Key::Event] = Protocol::Events::TransferOperator;
    msg[Protocol::Key::OldOperatorID] = oldClient->userID;
    msg[Protocol::Key::NewOperatorID] = newClient->userID;
    publishCommunication(msg, sender, requestId);
    return true;
}

std::vector<char> Server::pack(const int timeStep)
{
    std::size_t totalSize = calculateTotalSize();
    std::vector<char> buffer(totalSize);
    std::size_t offset = 0;
    std::cout << "[Server][pack] begin timestep=" << timeStep
              << ", totalSize=" << totalSize << std::endl;

    // Time Step
    std::memcpy(buffer.data() + offset, &timeStep, sizeof(int));
    offset += sizeof(int);

    for (const auto& info : *m_objects)
    {
        if (info.object == nullptr)
        {
            std::cout << "[Server][pack] skip null object uuid=" << info.uuid
                      << ", format=" << static_cast<int>( info.format ) << std::endl;
            continue;
        }

        // UUID
        uint32_t uuidLen = static_cast<uint32_t>(info.uuid.size());
        std::cout << "[Server][pack] object uuid=" << info.uuid
                  << ", format=" << static_cast<int>( info.format )
                  << ", currentImportedTimeStep=" << info.currentImportedTimeStep
                  << std::endl;

        std::memcpy(buffer.data() + offset, &uuidLen, sizeof(uint32_t));
        offset += sizeof(uint32_t);

        std::memcpy(buffer.data() + offset, info.uuid.data(), uuidLen);
        offset += uuidLen;

        // CurrentImportedTimeStep
        int currentImportedTimeStep = info.currentImportedTimeStep;
        std::memcpy(buffer.data() + offset, &currentImportedTimeStep, sizeof(int));
        offset += sizeof(int);

        // Object
        switch (info.format)
        {
        case ObjectInfoExtractor::ClientServerPointObject:
        case ObjectInfoExtractor::InsituServerPointObject:
        case ObjectInfoExtractor::PointObjectKVSML:
        {
            auto* pointObject = static_cast<kvs::PointObject*>(info.object);

            const std::size_t numberOfVertices = pointObject->numberOfVertices();                                  // numberOfVertices
            std::cout << "[Server][pack] point vertices=" << numberOfVertices
                      << ", coords=" << pointObject->coords().size()
                      << ", colors=" << pointObject->colors().size()
                      << ", normals=" << pointObject->normals().size()
                      << std::endl;
            std::memcpy(buffer.data() + offset, &numberOfVertices, sizeof(size_t));
            offset += sizeof(size_t);

            const auto& coords = pointObject->coords();                                            // coords
            std::memcpy(buffer.data() + offset, coords.data(), sizeof(kvs::Real32) * 3 * numberOfVertices);
            offset += sizeof(kvs::Real32) * 3 * numberOfVertices;

            const auto& colors = pointObject->colors();                                            // colors
            std::memcpy(buffer.data() + offset, colors.data(), sizeof(kvs::UInt8) * 3 * numberOfVertices);
            offset += sizeof(kvs::UInt8) * 3 * numberOfVertices;

            const auto& normals = pointObject->normals();                                           // normals
            std::memcpy(buffer.data() + offset, normals.data(), sizeof(kvs::Real32) * 3 * numberOfVertices);
            offset += sizeof(kvs::Real32) * 3 * numberOfVertices;

            const auto& minObjectCoords = pointObject->minObjectCoord();                                    // minObjectCoords
            std::memcpy(buffer.data() + offset, minObjectCoords.data(), sizeof(kvs::Real32) * 3);
            offset += sizeof(kvs::Real32) * 3;

            const auto& maxObjectCoords = pointObject->maxObjectCoord();                                    // maxObjectCoords
            std::memcpy(buffer.data() + offset, maxObjectCoords.data(), sizeof(kvs::Real32) * 3);
            offset += sizeof(kvs::Real32) * 3;
            break;
        }
        case ObjectInfoExtractor::PointObjectLAS:
        case ObjectInfoExtractor::PointObjectPTS:
        {
            auto* pointObject = static_cast<kvs::PointObject*>(info.object);

            const std::size_t numberOfVertices = pointObject->numberOfVertices();                                  // numberOfVertices
            std::memcpy(buffer.data() + offset, &numberOfVertices, sizeof(size_t));
            offset += sizeof(size_t);

            const auto& coords = pointObject->coords();                                            // coords
            std::memcpy(buffer.data() + offset, coords.data(), sizeof(kvs::Real32) * 3 * numberOfVertices);
            offset += sizeof(kvs::Real32) * 3 * numberOfVertices;

            const auto& colors = pointObject->colors();                                            // colors
            std::memcpy(buffer.data() + offset, colors.data(), sizeof(kvs::UInt8) * 3 * numberOfVertices);
            offset += sizeof(kvs::UInt8) * 3 * numberOfVertices;

            const auto& minObjectCoords = pointObject->minObjectCoord();                                    // minObjectCoords
            std::memcpy(buffer.data() + offset, minObjectCoords.data(), sizeof(kvs::Real32) * 3);
            offset += sizeof(kvs::Real32) * 3;

            const auto& maxObjectCoords = pointObject->maxObjectCoord();                                    // maxObjectCoords
            std::memcpy(buffer.data() + offset, maxObjectCoords.data(), sizeof(kvs::Real32) * 3);
            offset += sizeof(kvs::Real32) * 3;
            break;
        }
        case ObjectInfoExtractor::ServerGlyphObject:
        case ObjectInfoExtractor::PolygonObjectKVSML:
        case ObjectInfoExtractor::PolygonObjectSTL:
        {
            auto* polygonObject = static_cast<kvs::PolygonObject*>(info.object);

            const kvs::PolygonObject::PolygonType polygonType = polygonObject->polygonType();                       // polygonType
            std::memcpy(buffer.data() + offset, &polygonType, sizeof(kvs::PolygonObject::PolygonType));
            offset += sizeof(kvs::PolygonObject::PolygonType);

            const kvs::PolygonObject::ColorType colorType = polygonObject->colorType();                             // colorType
            std::memcpy(buffer.data() + offset, &colorType, sizeof(kvs::PolygonObject::ColorType));
            offset += sizeof(kvs::PolygonObject::ColorType);

            const kvs::PolygonObject::NormalType normalType = polygonObject->normalType();                          // normalType
            std::memcpy(buffer.data() + offset, &normalType, sizeof(kvs::PolygonObject::NormalType));
            offset += sizeof(kvs::PolygonObject::NormalType);

            const std::size_t nCoords = polygonObject->coords().size();                                                  // coords.size()
            std::memcpy(buffer.data() + offset, &nCoords, sizeof(size_t));
            offset += sizeof(size_t);

            const kvs::ValueArray<kvs::Real32> coords = polygonObject->coords();                                    // coords()
            std::memcpy(buffer.data() + offset, coords.data(), sizeof(kvs::Real32) * coords.size());
            offset += sizeof(kvs::Real32) * coords.size();

            const std::size_t nColors = polygonObject->colors().size();                                                  // colors.size()
            std::memcpy(buffer.data() + offset, &nColors, sizeof(size_t));
            offset += sizeof(size_t);

            const kvs::ValueArray<kvs::UInt8> colors = polygonObject->colors();                                     // colors()
            std::memcpy(buffer.data() + offset, colors.data(), sizeof(kvs::UInt8) * colors.size());
            offset += sizeof(kvs::UInt8) * colors.size();

            const std::size_t nNormals = polygonObject->normals().size();                                                // normals.size()
            std::memcpy(buffer.data() + offset, &nNormals, sizeof(size_t));
            offset += sizeof(size_t);

            const kvs::ValueArray<kvs::Real32> normals = polygonObject->normals();                             // normals()
            std::memcpy(buffer.data() + offset, normals.data(), sizeof(kvs::Real32) * normals.size());
            offset += sizeof(kvs::Real32) * normals.size();

            const std::size_t nConnections = polygonObject->connections().size();                                        // connections.size()
            std::memcpy(buffer.data() + offset, &nConnections, sizeof(size_t));
            offset += sizeof(size_t);

            const kvs::ValueArray<kvs::UInt32> connections = polygonObject->connections();                        // connections()
            std::memcpy(buffer.data() + offset, connections.data(), sizeof(kvs::UInt32) * connections.size());
            offset += sizeof(kvs::UInt32) * connections.size();

            const std::size_t nOpacities = polygonObject->opacities().size();                                            // opacities.size()
            std::memcpy(buffer.data() + offset, &nOpacities, sizeof(size_t));
            offset += sizeof(size_t);

            const kvs::ValueArray<kvs::UInt8> opacities = polygonObject->opacities();                        // opacities()
            std::memcpy(buffer.data() + offset, opacities.data(), sizeof(kvs::UInt8) * opacities.size());
            offset += sizeof(kvs::UInt8) * opacities.size();

            const auto& minObjectCoords = polygonObject->minObjectCoord();                                      // minObjectCoords
            std::memcpy(buffer.data() + offset, minObjectCoords.data(), sizeof(kvs::Real32) * 3);
            offset += sizeof(kvs::Real32) * 3;

            const auto& maxObjectCoords = polygonObject->maxObjectCoord();                                      // maxObjectCoords
            std::memcpy(buffer.data() + offset, maxObjectCoords.data(), sizeof(kvs::Real32) * 3);
            offset += sizeof(kvs::Real32) * 3;
            break;
        }
#ifdef ASSIMP
        case ObjectInfoExtractor::PolygonObject3DS:
        case ObjectInfoExtractor::PolygonObjectFBX:
        {
            auto* texturedPolygonObject = static_cast<kvs::TexturedPolygonObject*>(info.object);
            const kvs::TexturedPolygonObject::PolygonType polygonType = texturedPolygonObject->polygonType();               // polygonType
            std::memcpy(buffer.data() + offset, &polygonType, sizeof(kvs::TexturedPolygonObject::PolygonType));
            offset += sizeof(kvs::TexturedPolygonObject::PolygonType);

            const kvs::TexturedPolygonObject::ColorType colorType = texturedPolygonObject->colorType();                     // colorType
            std::memcpy(buffer.data() + offset, &colorType, sizeof(kvs::TexturedPolygonObject::ColorType));
            offset += sizeof(kvs::TexturedPolygonObject::ColorType);

            const kvs::TexturedPolygonObject::NormalType normalType = texturedPolygonObject->normalType();                  // normalType
            std::memcpy(buffer.data() + offset, &normalType, sizeof(kvs::TexturedPolygonObject::NormalType));
            offset += sizeof(kvs::TexturedPolygonObject::NormalType);

            const std::size_t nCoords = texturedPolygonObject->coords().size();                                                  // coords.size()
            std::memcpy(buffer.data() + offset, &nCoords, sizeof(size_t));
            offset += sizeof(size_t);

            const kvs::ValueArray<kvs::Real32> coords = texturedPolygonObject->coords();                                    // coords()
            std::memcpy(buffer.data() + offset, coords.data(), sizeof(kvs::Real32) * coords.size());
            offset += sizeof(kvs::Real32) * coords.size();

            const std::size_t nColors = texturedPolygonObject->colors().size();                                                  // colors.size()
            std::memcpy(buffer.data() + offset, &nColors, sizeof(size_t));
            offset += sizeof(size_t);

            const kvs::ValueArray<kvs::UInt8> colors = texturedPolygonObject->colors();                              // colors()
            std::memcpy(buffer.data() + offset, colors.data(), sizeof(kvs::UInt8) * colors.size());
            offset += sizeof(kvs::UInt8) * colors.size();

            const std::size_t nNormals = texturedPolygonObject->normals().size();                                                // normals.size()
            std::memcpy(buffer.data() + offset, &nNormals, sizeof(size_t));
            offset += sizeof(size_t);

            const kvs::ValueArray<kvs::Real32> normals = texturedPolygonObject->normals();                             // normals()
            std::memcpy(buffer.data() + offset, normals.data(), sizeof(kvs::Real32) * normals.size());
            offset += sizeof(kvs::Real32) * normals.size();

            const std::size_t nConnections = texturedPolygonObject->connections().size();                                        // connections.size()
            std::memcpy(buffer.data() + offset, &nConnections, sizeof(size_t));
            offset += sizeof(size_t);

            const kvs::ValueArray<kvs::UInt32> connections = texturedPolygonObject->connections();                        // connections()
            std::memcpy(buffer.data() + offset, connections.data(), sizeof(kvs::UInt32) * connections.size());
            offset += sizeof(kvs::UInt32) * connections.size();

            const std::size_t nOpacities = texturedPolygonObject->opacities().size();                                            // opacities.size()
            std::memcpy(buffer.data() + offset, &nOpacities, sizeof(size_t));
            offset += sizeof(size_t);

            const kvs::ValueArray<kvs::UInt8> opacities = texturedPolygonObject->opacities();                        // opacities()
            std::memcpy(buffer.data() + offset, opacities.data(), sizeof(kvs::UInt8) * opacities.size());
            offset += sizeof(kvs::UInt8) * opacities.size();

            const std::size_t nTexture2DCoords = texturedPolygonObject->texture2DCoords().size();                                // texture2DCoords().size()
            std::memcpy(buffer.data() + offset, &nTexture2DCoords, sizeof(size_t));
            offset += sizeof(size_t);

            const kvs::ValueArray<kvs::Real32> texture2DCoords = texturedPolygonObject->texture2DCoords();                  // texture2DCoords()
            std::memcpy(buffer.data() + offset, texture2DCoords.data(), sizeof(kvs::Real32) * texture2DCoords.size());
            offset += sizeof(kvs::Real32) * texture2DCoords.size();

            const std::size_t nTextureIds = texturedPolygonObject->textureIds().size();                                          // textureIds().size()
            std::memcpy(buffer.data() + offset, &nTextureIds, sizeof(size_t));
            offset += sizeof(size_t);

            const kvs::ValueArray<kvs::UInt32> textureIds = texturedPolygonObject->textureIds();                          // textureIds()
            std::memcpy(buffer.data() + offset, textureIds.data(), sizeof(kvs::UInt32) * textureIds.size());
            offset += sizeof(kvs::UInt32) * textureIds.size();

            {
                const auto& mapColor = texturedPolygonObject->mapIdToColorArray();
                std::size_t mapSize = mapColor.size();
                memcpy(buffer.data() + offset, &mapSize, sizeof(size_t));
                offset += sizeof(size_t);

                for (auto& kv : mapColor)
                {
                    kvs::UInt32 id = kv.first;
                    memcpy(buffer.data() + offset, &id, sizeof(kvs::UInt32));
                    offset += sizeof(kvs::UInt32);

                    const auto& arr = kv.second;
                    std::size_t arrSize = arr.size();
                    memcpy(buffer.data() + offset, &arrSize, sizeof(size_t));
                    offset += sizeof(size_t);

                    memcpy(buffer.data() + offset, arr.data(), arrSize);
                    offset += arrSize;
                }
            }

            {
                const auto& mapW = texturedPolygonObject->mapIdToImageWidth();
                std::size_t mapSize = mapW.size();
                memcpy(buffer.data() + offset, &mapSize, sizeof(size_t));
                offset += sizeof(size_t);

                for (auto& kv : mapW)
                {
                    memcpy(buffer.data() + offset, &kv.first, sizeof(kvs::UInt32));
                    offset += sizeof(kvs::UInt32);

                    memcpy(buffer.data() + offset, &kv.second, sizeof(kvs::UInt32));
                    offset += sizeof(kvs::UInt32);
                }
            }

            {
                const auto& mapH = texturedPolygonObject->mapIdToImageHeight();
                std::size_t mapSize = mapH.size();
                memcpy(buffer.data() + offset, &mapSize, sizeof(size_t));
                offset += sizeof(size_t);

                for (auto& kv : mapH)
                {
                    memcpy(buffer.data() + offset, &kv.first, sizeof(kvs::UInt32));
                    offset += sizeof(kvs::UInt32);

                    memcpy(buffer.data() + offset, &kv.second, sizeof(kvs::UInt32));
                    offset += sizeof(kvs::UInt32);
                }
            }

            const auto& minObjectCoords = texturedPolygonObject->minObjectCoord();                                      // minObjectCoords
            std::memcpy(buffer.data() + offset, minObjectCoords.data(), sizeof(kvs::Real32) * 3);
            offset += sizeof(kvs::Real32) * 3;

            const auto& maxObjectCoords = texturedPolygonObject->maxObjectCoord();                                      // maxObjectCoords
            std::memcpy(buffer.data() + offset, maxObjectCoords.data(), sizeof(kvs::Real32) * 3);
            offset += sizeof(kvs::Real32) * 3;
            break;
        }
#endif
        case ObjectInfoExtractor::LineObjectKVSML:
        {
            auto* lineObject = static_cast<kvs::LineObject*>(info.object);

            const kvs::LineObject::LineType lineType = lineObject->lineType();                                      // lineType
            std::memcpy(buffer.data() + offset, &lineType, sizeof(kvs::LineObject::LineType));
            offset += sizeof(kvs::LineObject::LineType);

            const kvs::LineObject::ColorType colorType = lineObject->colorType();                                   // colorType
            std::memcpy(buffer.data() + offset, &colorType, sizeof(kvs::LineObject::ColorType));
            offset += sizeof(kvs::LineObject::ColorType);

            const std::size_t nCoords = lineObject->coords().size();                                                     // coords.size()
            std::memcpy(buffer.data() + offset, &nCoords, sizeof(size_t));
            offset += sizeof(size_t);

            const kvs::ValueArray<kvs::Real32> coords = lineObject->coords();                                       // coords
            std::memcpy(buffer.data() + offset, coords.data(), sizeof(kvs::Real32) * coords.size());
            offset += sizeof(kvs::Real32) * coords.size();

            const std::size_t nColors = lineObject->colors().size();                                                     // colors.size()
            std::memcpy(buffer.data() + offset, &nColors, sizeof(size_t));
            offset += sizeof(size_t);

            const kvs::ValueArray<kvs::UInt8> colors = lineObject->colors();                                 // colors
            std::memcpy(buffer.data() + offset, colors.data(), sizeof(kvs::UInt8) * colors.size());
            offset += sizeof(kvs::UInt8) * colors.size();

            const std::size_t nNormals = lineObject->normals().size();                                                   // normals.size()
            std::memcpy(buffer.data() + offset, &nNormals, sizeof(size_t));
            offset += sizeof(size_t);

            const kvs::ValueArray<kvs::Real32> normals = lineObject->normals();                                // normals
            std::memcpy(buffer.data() + offset, normals.data(), sizeof(kvs::Real32) * normals.size());
            offset += sizeof(kvs::Real32) * normals.size();

            const std::size_t nConnections = lineObject->connections().size();                                           // connections.size()
            std::memcpy(buffer.data() + offset, &nConnections, sizeof(size_t));
            offset += sizeof(size_t);

            const kvs::ValueArray<kvs::UInt32> connections = lineObject->connections();
            std::memcpy(buffer.data() + offset, connections.data(), sizeof(kvs::UInt32) * connections.size());    // connections
            offset += sizeof(kvs::UInt32) * connections.size();

            const std::size_t nSizes = lineObject->sizes().size();                                                       // sizes.size()
            std::memcpy(buffer.data() + offset, &nSizes, sizeof(size_t));
            offset += sizeof(size_t);

            const kvs::ValueArray<kvs::Real32> sizes = lineObject->sizes();                                       // sizes
            std::memcpy(buffer.data() + offset, sizes.data(), sizeof(kvs::Real32) * sizes.size());
            offset += sizeof(kvs::Real32) * sizes.size();

            const auto& minObjectCoords = lineObject->minObjectCoord();                                         // minObjectCoords
            std::memcpy(buffer.data() + offset, minObjectCoords.data(), sizeof(kvs::Real32) * 3);
            offset += sizeof(kvs::Real32) * 3;

            const auto& maxObjectCoords = lineObject->maxObjectCoord();                                         // maxObjectCoords
            std::memcpy(buffer.data() + offset, maxObjectCoords.data(), sizeof(kvs::Real32) * 3);
            offset += sizeof(kvs::Real32) * 3;
            break;
        }
        default:
            break;
        }
    }
    return buffer;
}

size_t Server::calculateTotalSize() const
{
    std::size_t totalSize = 0;

    // Time Step
    totalSize += sizeof(int);

    for (const auto& info : *m_objects)
    {
        if (info.object == nullptr) continue;// nullptrである場合は送信しない

        // UUID
        totalSize += sizeof(uint32_t);
        totalSize += info.uuid.size();

        // CurrentImportedTimeStep
        totalSize += sizeof(int);

        // Object
        switch (info.format)
        {
        case ObjectInfoExtractor::ClientServerPointObject:
        case ObjectInfoExtractor::InsituServerPointObject:
        case ObjectInfoExtractor::PointObjectKVSML:
        {
            auto* pointObject = static_cast<kvs::PointObject*>(info.object);
            std::size_t numberOfVertices = pointObject->numberOfVertices();
            totalSize += sizeof(size_t);                                // numberOfVertices

            totalSize += sizeof(kvs::Real32) * 3 * numberOfVertices;    // coords
            totalSize += sizeof(kvs::UInt8) * 3 * numberOfVertices;     // colors
            totalSize += sizeof(kvs::Real32) * 3 * numberOfVertices;    // normals

            totalSize += sizeof(kvs::Real32) * 3;                       // minObjectCoords
            totalSize += sizeof(kvs::Real32) * 3;                       // maxObjectCoords
            break;
        }
        case ObjectInfoExtractor::PointObjectLAS:
        case ObjectInfoExtractor::PointObjectPTS:
        {
            auto* pointObject = static_cast<kvs::PointObject*>(info.object);
            std::size_t numberOfVertices = pointObject->numberOfVertices();
            totalSize += sizeof(size_t);                                // numberOfVertices

            totalSize += sizeof(kvs::Real32) * 3 * numberOfVertices;    // coords
            totalSize += sizeof(kvs::UInt8) * 3 * numberOfVertices;     // colors

            totalSize += sizeof(kvs::Real32) * 3;                       // minObjectCoords
            totalSize += sizeof(kvs::Real32) * 3;                       // maxObjectCoords
            break;
        }
        case ObjectInfoExtractor::ServerGlyphObject:
        case ObjectInfoExtractor::PolygonObjectKVSML:
        case ObjectInfoExtractor::PolygonObjectSTL:
        {
            auto* polygonObject = static_cast<kvs::PolygonObject*>(info.object);
            totalSize += sizeof(kvs::PolygonObject::PolygonType);                       // polygonType
            totalSize += sizeof(kvs::PolygonObject::ColorType);                         // colorType
            totalSize += sizeof(kvs::PolygonObject::NormalType);                        // normalType

            totalSize += sizeof(size_t);                                                // coords.size()
            totalSize += sizeof(kvs::Real32) * polygonObject->coords().size();       // coords

            totalSize += sizeof(size_t);                                                // colors.size()
            totalSize += sizeof(kvs::UInt8) * polygonObject->colors().size();       // colors

            totalSize += sizeof(size_t);                                                // normals.size()
            totalSize += sizeof(kvs::Real32) * polygonObject->normals().size();      // normals

            totalSize += sizeof(size_t);                                                // connections.size()
            totalSize += sizeof(kvs::UInt32) * polygonObject->connections().size();  // connections

            totalSize += sizeof(size_t);                                                // opacities.size()
            totalSize += sizeof(kvs::UInt8) * polygonObject->opacities().size();    // opacities

            totalSize += sizeof(kvs::Real32) * 3;                                       // minObjectCoords
            totalSize += sizeof(kvs::Real32) * 3;                                       // maxObjectCoords
            break;
        }
#ifdef ASSIMP
        case ObjectInfoExtractor::PolygonObject3DS:
        case ObjectInfoExtractor::PolygonObjectFBX:
        {
            auto* texturedPolygonObject = static_cast<kvs::TexturedPolygonObject*>(info.object);
            totalSize += sizeof(kvs::TexturedPolygonObject::PolygonType);                           // PolygonType
            totalSize += sizeof(kvs::TexturedPolygonObject::ColorType);                             // ColorType
            totalSize += sizeof(kvs::TexturedPolygonObject::NormalType);                            // NormalType

            totalSize += sizeof(size_t);                                                            // coords.size()
            totalSize += sizeof(kvs::Real32) * texturedPolygonObject->coords().size();           // coords

            totalSize += sizeof(size_t);                                                            // colors.size()
            totalSize += sizeof(kvs::UInt8) * texturedPolygonObject->colors().size();            // colors

            totalSize += sizeof(size_t);                                                            // normals.size()
            totalSize += sizeof(kvs::Real32) * texturedPolygonObject->normals().size();          // normals

            totalSize += sizeof(size_t);                                                            // connections.size()
            totalSize += sizeof(kvs::UInt32) * texturedPolygonObject->connections().size();      // connections

            totalSize += sizeof(size_t);                                                            // opacities.size()
            totalSize += sizeof(kvs::UInt8) * texturedPolygonObject->opacities().size();         // opacities

            totalSize += sizeof(size_t);                                                            // texture2DCoords.size()
            totalSize += sizeof(kvs::Real32) * texturedPolygonObject->texture2DCoords().size();  // texture2DCoords

            totalSize += sizeof(size_t);                                                            // textureIds.size()
            totalSize += sizeof(kvs::UInt32) * texturedPolygonObject->textureIds().size();       // textureIds

            totalSize += sizeof(size_t);                                                            // mapIdColorArray
            for (const auto& kv : texturedPolygonObject->mapIdToColorArray())
            {
                const kvs::UInt32 id = kv.first;
                const std::size_t size = kv.second.size();

                totalSize += sizeof(kvs::UInt32);                                                   // id
                totalSize += sizeof(size_t);                                                        // array size
                totalSize += sizeof(kvs::UInt8) * size;                                             // RGBA bytes
            }

            totalSize += sizeof(size_t);
            for (const auto& kv : texturedPolygonObject->mapIdToImageWidth())                      // mapIdImageWidth
            {
                totalSize += sizeof(kvs::UInt32);                                                   // id
                totalSize += sizeof(kvs::UInt32);                                                   // width
            }

            totalSize += sizeof(size_t);
            for (const auto& kv : texturedPolygonObject->mapIdToImageHeight())                     // mapIdImageHeight
            {
                totalSize += sizeof(kvs::UInt32);                                                   // id
                totalSize += sizeof(kvs::UInt32);                                                   // height
            }

            totalSize += sizeof(kvs::Real32) * 3;                                                   // minObjectCoords
            totalSize += sizeof(kvs::Real32) * 3;                                                   // maxObjectCoords
            break;
        }
#endif
        case ObjectInfoExtractor::LineObjectKVSML:
        {
            auto* lineObject = static_cast<kvs::LineObject*>(info.object);
            totalSize += sizeof(kvs::LineObject::LineType);                         // lineType
            totalSize += sizeof(kvs::LineObject::ColorType);                        // colorType

            totalSize += sizeof(size_t);                                            // coords.size()
            totalSize += sizeof(kvs::Real32) * lineObject->coords().size();      // coords

            totalSize += sizeof(size_t);                                            // colors.size()
            totalSize += sizeof(kvs::UInt8) * lineObject->colors().size();      // colors

            totalSize += sizeof(size_t);                                            // normals.size()
            totalSize += sizeof(kvs::Real32) * lineObject->normals().size();     // normals

            totalSize += sizeof(size_t);                                            // connections.size()
            totalSize += sizeof(kvs::UInt32) * lineObject->connections().size(); // connections

            totalSize += sizeof(size_t);                                            // sizes.size()
            totalSize += sizeof(kvs::Real32) * lineObject->sizes().size();       // sizes

            totalSize += sizeof(kvs::Real32) * 3;                                   // minObjectCoords
            totalSize += sizeof(kvs::Real32) * 3;                                   // maxObjectCoords
            break;
        }
        default:
            break;
        }
    }
    return totalSize;
}

void Server::LastStepMonitorLoop()
{
    std::cout << "[Server] LastStepMonitorLoop() start" << std::endl;

    int old_last_time_step = -1;

    // メインスレッドでの m_last_step_monitor_is_running の値の変更を監視し
    // true -> false になったら終了する
    while (m_last_step_monitor_is_running.load())
    {
        ParticleMonitor pm;
        pm.check();

        if (pm.stepExisted())
        {
            const int new_last_time_step = pm.particleStatusFile().getLatestTimeStep();
            std::cout << "[Server] LastStepMonitorLoop() last step: " << new_last_time_step << std::endl;

            // last step が更新された場合
            if (new_last_time_step >= 0 && new_last_time_step > old_last_time_step)
            {
                std::cout << "[Server] LastStepMonitorLoop() updated: " << old_last_time_step << " -> " << new_last_time_step << std::endl;

                old_last_time_step = new_last_time_step;

                // m_objects の max timestep を更新（対象フォーマットのみ）
                if (m_objects)
                {
                    for (auto& info : *m_objects)
                    {
                        if (info.format == ObjectInfoExtractor::Format::InsituServerPointObject ||
                            info.format == ObjectInfoExtractor::Format::ServerGlyphObject)
                        {
                            info.timeStep.second = std::max(info.timeStep.first, new_last_time_step);
                        }
                    }
                }

                nlohmann::json msg;
                msg[Protocol::Key::Event] = Protocol::Events::LatestTimeStep;
                msg[Protocol::Key::UpdateMaxTimeStep] = new_last_time_step;

                m_u_web_sockets.publish(k_text_topic, msg.dump(), uWS::OpCode::TEXT);
            }
            else
            {
                // std::cout << "[Server] LastStepMonitorLoop() no update. last = " << old_last_time_step << std::endl;
            }
        }
        else
        {
            std::cout << "[Server] LastStepMonitorLoop() Time step is not existed." << std::endl;
        }

        std::cout << "[Server] LastStepMonitorLoop() working.." << std::endl;
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }

    std::cout << "[Server] LastStepMonitorLoop() end" << std::endl;
}

void Server::PlotOverTimeSenderLoop()
{
    static int lastSendTimeStep = -1; // 前回どのタイムステップまでクライアントに送信したのかを記録する
    int startTimeStep, latestTimeStep; // state.txtのSTART_STEP, LATEST_STEPを格納
    int kBatch = 0;// 送信する予定のタイムステップの総数(ex.0~3の場合 kBatch = 4)

    // state.txtを読み込む処理
    // メインスレッドでの m_plot_over_time_sender_is_running の値の変更を監視し
    // true -> false になったら終了する
    while (m_plot_over_time_sender_is_running.load())
    {
        ParticleMonitor pm;
        pm.check();

        if (pm.stepExisted())
        {
            startTimeStep  = pm.particleStatusFile().getStartTimeStep();
            latestTimeStep = pm.particleStatusFile().getLatestTimeStep();
            // std::cout << "[Server] PlotOverTimeSenderLoop() latest time step: "    << latestTimeStep    << std::endl;
            // std::cout << "[Server] PlotOverTimeSenderLoop() start time step: "     << startTimeStep     << std::endl;
            // std::cout << "[Server] PlotOverTimeSenderLoop() last send time step: " << lastSendTimeStep  << std::endl;

            if (startTimeStep < 0)  std::cout << "[Server] PlotOverTimeSenderLoop() start time step is invalid"  << std::endl;
            if (latestTimeStep < 0) std::cout << "[Server] PlotOverTimeSenderLoop() latest time step is invalid" << std::endl;

            if (lastSendTimeStep == -1) kBatch = latestTimeStep - startTimeStep + 1; // 初回
            else kBatch = latestTimeStep - lastSendTimeStep; // 2回目以降

            if ( kBatch > 0 ) std::cout << "[Server] PlotOverTimeSenderLoop() kBatch: " << kBatch << std::endl;

            nlohmann::json samples = nlohmann::json::array();
            
            for(int i = 0; i < kBatch; ++i)
            {
                std::unique_ptr<vismodule::KVSMLObjectPlotOverTime> kvsmlObjectPOT;
                bool pot_mask = false;
                int timeStep = (lastSendTimeStep + 1) + i;

                // 指定したtime stepのPlot Over Timeを取得する
                bool result = false;
                kvsmlObjectPOT = std::make_unique<vismodule::KVSMLObjectPlotOverTime>();
                result = GeneratePOTIS(timeStep, *m_pot_property, kvsmlObjectPOT);

                if ( !result ) continue; // データファイルが存在しないタイムステップはスキップ

                vismodule::ValueArray<float> valuesOnTime;
                valuesOnTime = kvsmlObjectPOT->values_on_time();

                nlohmann::json valueArray = nlohmann::json::array();
                for(int j = 0; j < valuesOnTime.size(); ++j)
                {
                    double v = double(valuesOnTime[j]); // FIXME:実際の物理量を入れてください
                    valueArray.push_back( v );
                }

                nlohmann::json one;
                one[Protocol::Key::TimeStep]    = timeStep;
                one[Protocol::Key::ValueOnTime] = std::move( valueArray );
                one[Protocol::Key::Mask] = kvsmlObjectPOT->mask();
                one[Protocol::Key::SampleState] = kvsmlObjectPOT->mask() ? "valid" : "outside_domain";

                samples.push_back( std::move( one ) );
            }

            lastSendTimeStep = latestTimeStep; // 最後に送ったタイムステップの更新

            nlohmann::json msg;
            msg[Protocol::Key::Event]   = Protocol::Events::PlotOverTimeParameter;
            msg[Protocol::Key::Samples] = std::move( samples );

            std::string payload = msg.dump();

            m_u_web_sockets.getLoop()->defer([payload, this]() {
                m_u_web_sockets.publish( k_text_topic, payload, uWS::OpCode::TEXT );
            });
        }
        else
        {
            std::cout << "[Server] PlotOverTimeSenderLoop() Time step is not existed." << std::endl;
        }

        std::cout << "[Server] PlotOverTimeSenderLoop() working.." << std::endl;
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }

    std::cout << "[Server] PlotOverTimeSenderLoop() end" << std::endl;
}

nlohmann::json Server::appliedPOTObservation() const
{
    nlohmann::json observation;
    observation[Protocol::Key::DatasetId] = m_pot_dataset_id;
    observation[Protocol::Key::Coords] = m_pot_property->m_target_point;
    observation[Protocol::Key::RangeStart] = m_multi_volume_property_list->m_total_start_steps;
    observation[Protocol::Key::RangeEnd] = m_multi_volume_property_list->m_total_last_step;
    return observation;
}

nlohmann::json Server::potSnapshot() const
{
    const auto applied = appliedPOTObservation();
    nlohmann::json message;
    message[Protocol::Key::Event] = Protocol::Events::PlotOverTimeParameter;
    message[Protocol::Key::Enable] = m_pot_property->m_plot_flag;
    message[Protocol::Key::Coords] = m_pot_property->m_target_point;
    message[Protocol::Key::AppliedObservation] = applied;
    message[Protocol::Key::Snapshot] = true;
    // A retained result is only exposed as the result of its actual observation.
    if ( m_pot_observation == applied )
    {
        message[Protocol::Key::Observation] = m_pot_observation;
        message[Protocol::Key::Samples] = m_pot_samples;
        message[Protocol::Key::CalculationState] = m_pot_state;
    }
    else
    {
        message[Protocol::Key::Observation] = applied;
        message[Protocol::Key::Samples] = nlohmann::json::array();
        message[Protocol::Key::CalculationState] = m_pot_property->m_plot_flag ? "pending" : "idle";
    }
    return message;
}

void Server::sendPOTMessage( const nlohmann::json& message )
{
    const std::string payload = message.dump();
    // App::publish batches small messages until the next loop iteration. Direct
    // sends outside the receive callback stream progress during the full sweep.
    for ( const auto& entry : m_clients )
    {
        auto* socket = entry.second->text_ws;
        if ( !socket ) continue;
        auto& state = *entry.second;
        socket->cork([socket, &payload, &state]() {
            if ( socket->send( payload, uWS::OpCode::TEXT ) == uWS::WebSocket<false, true, PerSocket>::DROPPED )
                state.pot_snapshot_pending = true;
        });
    }
}

void Server::flushPOTSnapshot( uWS::WebSocket<false, true, PerSocket>* ws )
{
    auto state = ws->getUserData()->state;
    if ( !state || !state->pot_snapshot_pending || ws->getBufferedAmount() != 0 ) return;
    state->pot_snapshot_pending = false;
    if ( m_pot_dataset_id.empty() ) return;
    // A slow peer recovers from the one retained result after its socket drains.
    // No second computation or unbounded per-peer result queue is created.
    auto message = potSnapshot();
    if ( ws->send(message.dump(), uWS::OpCode::TEXT) == uWS::WebSocket<false, true, PerSocket>::DROPPED )
        state->pot_snapshot_pending = true;
}

void Server::generatePOTCS()
{
    if ( !m_pot_property->m_plot_flag || m_pot_dataset_id.empty() ) return;
    const auto observation = appliedPOTObservation();
    if ( m_pot_observation == observation && m_pot_state == "complete" ) return;

    std::string path;
    for ( const auto& info : *m_objects )
        if ( info.format == ObjectInfoExtractor::Format::ClientServerPointObject && info.uuid == m_pot_dataset_id )
        {
            path = Worker::toNativePath( info.directory );
            break;
        }
    const PlotOverTimeProperty property = *m_pot_property;
    const int first = m_multi_volume_property_list->m_total_start_steps;
    const int last = m_multi_volume_property_list->m_total_last_step;
    m_pot_observation = observation;
    m_pot_samples = nlohmann::json::array();
    m_pot_state = "computing";
    nlohmann::json message;
    message[Protocol::Key::Event] = Protocol::Events::PlotOverTimeParameter;
    message[Protocol::Key::Observation] = observation;
    message[Protocol::Key::AppliedObservation] = observation;
    message[Protocol::Key::CalculationState] = m_pot_state;
    message[Protocol::Key::Snapshot] = true;
    sendPOTMessage( message );
    message.erase( Protocol::Key::Snapshot );
    message.erase( Protocol::Key::AppliedObservation );

    bool success = !path.empty() && first <= last;
    if ( success )
    {
        SendPlotOverTimePropertySignal( property );
        for ( int step = first; ; ++step )
        {
            SendGeneratePlotOverTimeSignal( path, step );
            const auto sample = GeneratePOTCS( path, step, property, *m_multi_volume_property_list );
            success = success && sample.success;
            nlohmann::json one;
            one[Protocol::Key::TimeStep] = step;
            one[Protocol::Key::ValueOnTime] = sample.values; // NaN serializes to JSON null.
            one[Protocol::Key::Mask] = sample.mask;
            one[Protocol::Key::SampleState] = !sample.success ? "failed" : sample.mask ? "valid" : "outside_domain";
            m_pot_samples.push_back( one );
            message[Protocol::Key::Samples] = nlohmann::json::array({one});
            sendPOTMessage( message );
            if ( step == last ) break; // Also avoids overflowing INT_MAX.
        }
    }
    m_pot_state = success ? "complete" : "failed";
    message.erase( Protocol::Key::Samples );
    message[Protocol::Key::CalculationState] = m_pot_state;
    sendPOTMessage( message );
}
