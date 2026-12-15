#include "MCPWorker.h"
#include "MCPProtocol.h"
#include "../../Shared/JsonKeys.h"
#include <QBuffer>
#include <QUuid>

// GUIの対応表から得たコマンド名の集合を保持する。
MCPWorker::MCPWorker( const QSet<QString>& supportedCommands, QObject* parent ) : QObject( parent ),
    m_supported_commands( supportedCommands ),
    m_session( QUuid::createUuid().toString( QUuid::WithoutBraces ) ) {}

void MCPWorker::start()
{
    QString error;
    m_channel = std::make_unique<MCPFileChannel>(); // File resources originate in this thread
    if( !m_channel->open( qEnvironmentVariable( "PBVR_CTRL_DIR" ), error ) )
    { fail( error ); return; }
    m_discard = m_channel->discardInitialFragment();
    m_running = true;
    m_timer = new QTimer( this );
    connect( m_timer, &QTimer::timeout, this, &MCPWorker::poll );
    m_timer->start( 200 );
}

void MCPWorker::stop()
{
    m_running = false;
    if( m_timer ) m_timer->stop();
    if( m_channel ) m_channel->close();
    m_channel.reset();
    m_pending.clear();
    m_active.clear();
}

void MCPWorker::fail( const QString& message )
{
    emit logEntry( "error", message );
    stop();
}

void MCPWorker::respond( const QJsonValue& id, const QVariantMap& state,
                         const QString& code, const QString& message )
{
    const auto line = MCPProtocol::response( id, m_session, state, code, message );
    if( line.size() - 1 > MCPProtocol::MaxResponseLineSize )
    {
        const QString error = "The response exceeds 1 MiB.";
        emit logEntry( "error", "response_too_large: " + error );
        appendResponse( MCPProtocol::response( id, m_session, {}, "response_too_large", error ) );
        return;
    }
    appendResponse( line );
}

// 応答行を通信ログに追記し、要約があればドックに表示する。
void MCPWorker::appendResponse( const QByteArray& line, const QString& summary )
{
    QString error;
    if( !m_channel->append( line, error ) ) { fail( error ); return; }
    emit logEntry( "response", summary.isEmpty() ? QString::fromUtf8( line ).trimmed() : summary );
}

// 撮影画像をPNGに変換し、要求IDに対応する画像応答またはエラーを返す。
void MCPWorker::respondScreenshot( const QString& requestId, const QImage& screenshot )
{
    // Base64だけで応答上限を超えるPNGはJSON化せずに縮小する。
    constexpr int maxPngSize = MCPProtocol::MaxResponseLineSize / 4 * 3;
    QImage image = screenshot;
    int longEdge = qMax( image.width(), image.height() );
    QString code = "screenshot_too_large";
    QString message = "The screenshot response exceeds 1 MiB";
    while( true )
    {
        QByteArray png;
        QBuffer buffer( &png );
        if( !buffer.open( QIODevice::WriteOnly ) || !image.save( &buffer, "PNG" ) || png.isEmpty() )
        {
            code = "screenshot_encode_failed";
            message = "Failed to encode the screenshot as PNG";
            break;
        }

        if( png.size() <= maxPngSize )
        {
            const QVariantMap result{
                { QString::fromUtf8( Protocol::Key::McpImageData ), QString::fromLatin1( png.toBase64() ) },
                { QString::fromUtf8( Protocol::Key::McpImageWidth ), image.width() },
                { QString::fromUtf8( Protocol::Key::McpImageHeight ), image.height() }
            };
            const auto line = MCPProtocol::response( requestId, m_session, result );
            if( line.size() - 1 <= MCPProtocol::MaxResponseLineSize )
            {
                const auto summary = QStringLiteral( "Screenshot %1x%2, %3 PNG bytes (request_id=%4)" )
                    .arg( image.width() ).arg( image.height() ).arg( png.size() ).arg( requestId );
                appendResponse( line, summary );
                return;
            }
        }
        if( longEdge == 1 ) break;

        // 縮小のたびに元画像を使い、縦横比と画質を保つ。
        longEdge -= qMax( 1, longEdge / 4 );
        const auto size = screenshot.size().scaled( QSize( longEdge, longEdge ), Qt::KeepAspectRatio );
        image = screenshot.scaled( size.expandedTo( QSize( 1, 1 ) ), Qt::IgnoreAspectRatio, Qt::SmoothTransformation );
        if( image.isNull() )
        {
            code = "screenshot_encode_failed";
            message = "Failed to resize the screenshot";
            break;
        }
    }

    emit logEntry( "error", code + ": " + message );
    respond( requestId, {}, code, message );
}

void MCPWorker::complete( const QString& requestId, const QVariantMap& result,
                          const QString& code, const QString& message, const QImage& screenshot )
{
    if( !m_running || requestId != m_active ) return;
    if( !screenshot.isNull() ) respondScreenshot( requestId, screenshot );
    else
    {
        if( !code.isEmpty() ) emit logEntry( "error", code + ": " + message );
        respond( requestId, result, code, message );
    }
    m_active.clear();
}

void MCPWorker::poll()
{
    if( !m_running || !m_active.isEmpty() ) return;
    QString error;
    QByteArray bytes;
    if( !m_channel->read( bytes, error ) ) { fail( error ); return; }
    m_pending += bytes;
    while( m_running && m_active.isEmpty() )
    {
        const auto end = m_pending.indexOf( '\n' );
        if( end < 0 )
        {
            if( m_pending.size() > 65536 ) fail( "Command line exceeds 64 KiB; monitoring stopped" );
            return;
        }
        const auto line = m_pending.left( end );
        m_pending.remove( 0, end + 1 );
        if( m_discard ) { m_discard = false; continue; }
        if( line.size() > 65536 ) { fail( "Command line exceeds 64 KiB; monitoring stopped" ); return; }
        emit logEntry( "command", QString::fromUtf8( line ) );
        QString code, message;
        const auto request = MCPProtocol::parse( line, code, message );
        const auto idValue = request.value( "request_id" );
        const QJsonValue id = idValue.isString() && !idValue.toString().isEmpty()
            ? idValue : QJsonValue( QJsonValue::Null );
        const auto requestId = id.toString();
        if( !requestId.isEmpty() )
        {
            if( m_seen.contains( requestId ) )
            { code = "duplicate_request"; message = "request_id already received in this session"; }
            else m_seen.insert( requestId );
        }
        const auto command = request.value( QString::fromUtf8( Protocol::Key::McpCommand ) ).toString();
        if( code.isEmpty() && !m_supported_commands.contains( command ) )
        { code = "unsupported_command"; message = "Unknown MCP command"; }
        if( !code.isEmpty() )
        {
            emit logEntry( "error", code + ": " + message );
            respond( id, {}, code, message );
            continue;
        }
        m_active = requestId;
        const auto arguments = request.value( QString::fromUtf8( Protocol::Key::McpArguments ) ).toObject();
        emit commandRequested( requestId, command, arguments );
    }
}
