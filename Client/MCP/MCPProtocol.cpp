#include "MCPProtocol.h"
#include "../../Shared/JsonKeys.h"
#include <QJsonDocument>

QJsonObject MCPProtocol::parse( const QByteArray& line, QString& code, QString& message )
{
    const bool invalidUtf8 = QString::fromUtf8( line ).toUtf8() != line;
    QJsonParseError parseError;
    const auto doc = QJsonDocument::fromJson( line, &parseError );
    QJsonObject request = doc.object();
    const auto command = request.value( QString::fromUtf8( Protocol::Key::McpCommand ) );
    if( invalidUtf8 || parseError.error != QJsonParseError::NoError || !doc.isObject() )
    { code = "invalid_json"; message = "Expected a UTF-8 JSON object"; }
    else if( !request.value( "request_id" ).isString() ||
             request.value( "request_id" ).toString().isEmpty() ||
             !command.isString() )
    { code = "invalid_request"; message = "Nonempty request_id and Command strings are required"; }
    else if( !request.value( "version" ).isDouble() || request.value( "version" ).toDouble() != Version )
    { code = "unsupported_version"; message = "Expected version 1"; }
    else if( command.toString() == QString::fromUtf8( Protocol::Events::McpGetScreenshot ) ||
             command.toString() == QString::fromUtf8( Protocol::Events::McpListColorMapPresets ) ||
             command.toString() == QString::fromUtf8( Protocol::Events::McpGetAnimationKeyFrame ) ||
             command.toString() == QString::fromUtf8( Protocol::Events::McpDeleteAnimationKeyFrame ) ||
             command.toString() == QString::fromUtf8( Protocol::Events::McpDeleteAnimationAllKeyFrames ) ||
             command.toString() == QString::fromUtf8( Protocol::Events::McpPlayAnimation ) ||
             command.toString() == QString::fromUtf8( Protocol::Events::McpGetChatLog ) ||
             command.toString() == QString::fromUtf8( Protocol::Events::McpAddShareView ) ||
             command.toString() == QString::fromUtf8( Protocol::Events::McpGetShareList ) ||
             command.toString() == QString::fromUtf8( Protocol::Events::McpDisconnect ) )
    {
        const auto arguments = request.value( QString::fromUtf8( Protocol::Key::McpArguments ) );
        if( !arguments.isUndefined() && ( !arguments.isObject() || !arguments.toObject().isEmpty() ) )
        { code = "invalid_arguments"; message = command.toString() + " does not accept arguments"; }
    }
    else if( command.toString() == QString::fromUtf8( Protocol::Events::McpConnect ) ||
             command.toString() == QString::fromUtf8( Protocol::Events::Initialize ) ||
             command.toString() == QString::fromUtf8( Protocol::Events::McpSetGlyphParameter ) )
    {
        const auto arguments = request.value( QString::fromUtf8( Protocol::Key::McpArguments ) );
        if( !arguments.isUndefined() && !arguments.isObject() )
        { code = "invalid_arguments"; message = command.toString() + " arguments must be an object"; }
    }
    return request;
}

QByteArray MCPProtocol::response( const QJsonValue& id, const QString& session,
                                 const QVariantMap& state, const QString& code,
                                 const QString& message )
{
    QJsonObject object{ { "version", Version }, { "request_id", id },
                        { "session_id", session }, { "ok", code.isEmpty() } };
    if( code.isEmpty() ) object.insert( "result", QJsonObject::fromVariantMap( state ) );
    else object.insert( "error", QJsonObject{ { "code", code }, { "message", message } } );
    return QJsonDocument( object ).toJson( QJsonDocument::Compact ) + '\n';
}
