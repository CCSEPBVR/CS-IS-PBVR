#ifndef OBJECTINFOEXTRACTOR_H
#define OBJECTINFOEXTRACTOR_H

#include <iostream>
#include <filesystem>
#include <fstream>
#include <regex>
#include <optional>

#include <kvs/Vector>
#include <kvs/RGBColor>

#include <kvs/PointImporter>
#include <kvs/PolygonImporter>
#include <kvs/Stl>
#ifdef ASSIMP
#include "TexturedPolygonImporter.h"
#endif
#include <kvs/LineImporter>

class ObjectInfoExtractor
{
public:
    enum Format
    {
        Unknown                 = 0,    // Aka Error

        // ServerSide
        ClientServerPointObject = 1,    // Client Server side point object
        InsituServerPointObject = 2,    // Insitu Server side point object
        ServerGlyphObject       = 3,    // Server side point object

        // SideObject
        PointObjectKVSML        = 4,    // Point Object(.kvsml)
        PointObjectLAS          = 5,    // Point Object(.las)
        PointObjectPTS          = 6,    // Point Object(.pts)

        PolygonObjectKVSML      = 7,    // Nontexture Polygon Object(.kvsml)
        PolygonObjectSTL        = 8,    // Nontexture Polygon Object(.stl)
        PolygonObject3DS        = 9,    // Texture Polygon Object(.3ds)
        PolygonObjectFBX        = 10,   // Texture Polygon Object(.fbx)

        LineObjectKVSML         = 11,   // Line Object(.kvsml)
    };

    // CS または IS のサーバポイントオブジェクト形式かを返す。
    static bool isServerPointObject( Format format )
    {
        return format == ClientServerPointObject || format == InsituServerPointObject;
    }

    struct ObjectInfo
    {           
        // Common Object Info
        std::string uuid                    = "";
        bool tmpIsDisplay                   = true;
        bool isDisplay                      = false;
        bool tmpIsKeepInitial               = false;
        bool isKeepInitial                  = false;
        bool tmpIsKeepFinal                 = false;
        bool isKeepFinal                    = false;

        std::string name                    = "";                           // Base name
        std::string extension               = "";
        std::string directory               = "";                           // Directory path
        Format format                       = Format::Unknown;              // Detected format
        std::pair<int,int> timeStep         = { -1, -1 };                   // Min/Max timestep
        bool tmpIsFocus                     = false;
        bool isFocus                        = false;
        kvs::Vec3 minObjectCoord            = { 0, 0, 0 };
        kvs::Vec3 maxObjectCoord            = { 0, 0, 0 };
        kvs::Vec3 minExternalCoord          = { 0, 0, 0 };
        kvs::Vec3 maxExternalCoord          = { 0, 0, 0 };

        // Common Server Point Object Info
        int tmpParticleLimit                = 10000000;
        int particleLimit                   = 10000000;
        bool isEnsemble                     = false;
        float tmpExtraOpacityFactor         = 1.0;
        float extraOpacityFactor            = 1.0;

        // Client Server Point Object Info
        int numberOfVector                  = -1;
        int numberOfElements                = -1;
        int numberOfSubvolume               = -1;
        int numberOfNodes                   = -1;
        int elementType                     = -1;
        int fileType                        = -1;
        int stepNumber                      = -1;
        std::string tmpCoordinateX          = "";
        std::string coordinateX             = "";
        std::string tmpCoordinateY          = "";
        std::string coordinateY             = "";
        std::string tmpCoordinateZ          = "";
        std::string coordinateZ             = "";
        bool isExport                       = false;
        std::string exportFilePath          = "";

        // Nontexture Polygon Object Info
        kvs::RGBColor tmpPolygonColor       = { 128, 128, 128 };
        kvs::RGBColor polygonColor          = { 128, 128, 128 };
        float tmpPolygonOpacity             = 0.5;
        float polygonOpacity                = 0.5;

        // For Client
        kvs::ObjectBase* object             = nullptr;
        std::pair<int,int> objectID         = { -1, -1 };
        // kvs::Vec3 currentMinObjectCoord     = { 0, 0, 0 };
        // kvs::Vec3 currentMaxObjectCoord     = { 0, 0, 0 };

        int currentImportedTimeStep         = -1;
        bool needSameTimeStepReplace        = false;
    };

    explicit ObjectInfoExtractor( const std::string& filePath )
        : m_local_file_path( filePath )
    {
    }

    // requireLocalImport が true の場合は、選択した時刻と初期時刻をローカルで読み込める場合だけ情報を返す。
    std::optional<ObjectInfo> extractFromLocalFile( bool requireLocalImport = false )
    {
        std::filesystem::path pathObject( m_local_file_path );

        std::string baseName = pathObject.stem().string(); // "prefix_XXXXX"

        ObjectInfo objectInfo;
        std::size_t underscorePos = baseName.find( '_' );
        if( underscorePos != std::string::npos )
        {
            objectInfo.name = baseName.substr( 0, underscorePos );
        }
        else
        {
            objectInfo.name = baseName;
        }
        objectInfo.extension = pathObject.extension().string();
        objectInfo.directory = pathObject.parent_path().string();
        objectInfo.format    = extractFormat();
        objectInfo.timeStep  = extractTimeStep( requireLocalImport );
        if( requireLocalImport )
        {
            if( objectInfo.timeStep.first == -1 ) return std::nullopt;
            const int selectedStep = std::stoi( baseName.substr( underscorePos + 1 ) );
            if( selectedStep != objectInfo.timeStep.first )
            {
                auto selectedInfo = objectInfo;
                selectedInfo.timeStep.first = selectedStep;
                if( !extractMinMaxCoords( selectedInfo, true ) ) return std::nullopt;
            }
        }
        if( !extractMinMaxCoords( objectInfo, requireLocalImport ) && requireLocalImport ) return std::nullopt;

        // std::cout << "Name                  :" << objectInfo.name      << std::endl;
        // std::cout << "Directory             :" << objectInfo.directory << std::endl;
        // std::cout << "Format                :" << objectInfo.format    << std::endl;
        // std::cout << "TimeStep(min, max)    :" << objectInfo.timeStep.first << ", " << objectInfo.timeStep.second << std::endl;

        if( objectInfo.format == Format::Unknown ) return std::nullopt;
        if( objectInfo.timeStep.first == -1 || objectInfo.timeStep.second == -1 ) return std::nullopt;
        return objectInfo;
    }

    static std::string formatToString( Format format )
    {
        switch( format )
        {
        case Unknown:
            return "Unknow";
        case ClientServerPointObject:
            return "Server Point Object(CS)";
        case InsituServerPointObject:
            return "Server Point Object(IS)";
        case ServerGlyphObject:
            return "Server Glyph Object";
        case PointObjectKVSML:
            return "PointObject(KVSML)";
        case PointObjectLAS:
            return "las";
        case PointObjectPTS:
            return "pts";
        case PolygonObjectKVSML:
            return "PolygonObject(KVSML)";
        case PolygonObjectSTL:
            return "stl";
        case PolygonObject3DS:
            return "3ds";
        case PolygonObjectFBX:
            return "fbx";
        case LineObjectKVSML:
            return "LineObject(KVSML)";
        default:
            return "Unknow";
        }
    }

private:
    std::string m_local_file_path;

    Format extractFormat()
    {
        std::filesystem::path pathObject( m_local_file_path );
        std::string extension = pathObject.extension().string(); // 拡張子を取得
        std::transform( extension.begin(), extension.end(), extension.begin(), []( unsigned char c ){ return std::tolower(c); } ); // 小文字化

        if( extension == ".kvsml" )
        {
            // 簡易 XML 判定（タグ検索）// FIXME: 簡易的なものなのでtinyxml2などを使用することを考慮されたほうがいいかと。
            std::ifstream file( m_local_file_path );
            if( file.is_open() )
            {
                std::string line;
                while( std::getline( file, line ) )
                {
                    // 空白削除
                    line.erase( std::remove_if(line.begin(), line.end(), ::isspace), line.end() );

                    if( line.find("<PointObject") != std::string::npos )
                    {
                        return Format::PointObjectKVSML;
                    }
                    else if( line.find("<PolygonObject") != std::string::npos )
                    {
                        return Format::PolygonObjectKVSML;
                    }
                    else if( line.find("<LineObject") != std::string::npos )
                    {
                        return Format::LineObjectKVSML;
                    }
                }
                // タグが見つからなかった場合
                return Format::Unknown;
            }
            else
            {
                std::cerr << "Failed to open file: " << m_local_file_path << std::endl;
                return Format::Unknown;
            }
        }
        else if( extension == ".las" ) return Format::PointObjectLAS;
        else if( extension == ".pts" ) return Format::PointObjectPTS;
        else if( extension == ".stl" ) return Format::PolygonObjectSTL;
        else if( extension == ".3ds" ) return Format::PolygonObject3DS;
        else if( extension == ".fbx" ) return Format::PolygonObjectFBX;

        // サーバ側で許可されている拡張子
        static const std::string serverExtensions[] =
            {
                ".pfi", ".pfl", ".stl", ".vtp", ".xyz", ".vtr",
                ".vtk", ".vti", ".vts", ".pvts", ".inp", ".vtu",
                ".pvtu", ".vtm", ".case"
            };

        for( const auto& e: serverExtensions )
        {
            if( extension == e ) return Format::ClientServerPointObject;
        }

        return Format::Unknown;
    }

    std::pair<int,int> extractTimeStep( bool requireLocalImport )
    {
        std::filesystem::path pathObject( m_local_file_path );
        std::string baseName = pathObject.stem().string();  // 拡張子除去

        auto underscorePosition = baseName.find('_');
        if( underscorePosition == std::string::npos )
        {
            std::cout << "No underscore found in filename: " << baseName << std::endl;
            return std::pair<int,int>( -1, -1 );
        }

        std::string prefix = baseName.substr( 0, underscorePosition );
        // std::cout << "Prefix detected: " << prefix << std::endl;

        // 正規表現: prefix_ + 5桁数字
        const std::regex regex( requireLocalImport ? R"(^([^_]+)_(\d{5})$)" : "^" + prefix + "_(\\d{5})\\..*$" );
        if( requireLocalImport && !std::regex_match( baseName, regex ) ) return { -1, -1 };

        int minTimeStep = std::numeric_limits<int>::max();
        int maxTimeStep = std::numeric_limits<int>::min();
        bool foundValid = false;

        std::filesystem::path dirPath = pathObject.parent_path();
        if( std::filesystem::exists( dirPath ) && std::filesystem::is_directory( dirPath ) )
        {
            for( const auto& entry : std::filesystem::directory_iterator( dirPath ) )
            {
                if( !entry.is_regular_file() ) continue;

                if( requireLocalImport && entry.path().extension() != pathObject.extension() ) continue;
                std::string fileName = requireLocalImport ? entry.path().stem().string() : entry.path().filename().string();
                std::smatch match;
                if( std::regex_match( fileName, match, regex ) && ( !requireLocalImport || match[1].str() == prefix ) )
                {
                    int value = std::stoi( match[requireLocalImport ? 2 : 1].str() );
                    // std::cout << "Found valid 5-digit timestep: " << value << " in file: " << fileName << std::endl;

                    minTimeStep = std::min( minTimeStep, value );
                    maxTimeStep = std::max( maxTimeStep, value );
                    foundValid = true;
                }
            }
        }

        if( foundValid )
        {
            return std::pair<int,int>( minTimeStep, maxTimeStep );
        }
        else
        {
            std::cerr << "No valid 5-digit timestep found in directory." << std::endl;
            return std::pair<int,int>( -1, -1 );
        }
    }

    bool extractMinMaxCoords( ObjectInfo& info, bool requireLocalImport )
    {
// HACK: Windows環境では\\にしないとkvsml形式のデータが上手くインポートされない。
#ifdef _WIN32
        const char path_sep = '\\';
#else
        const char path_sep = '/';
#endif

        std::ostringstream oss;
        oss << info.directory << path_sep
            << info.name << "_"
            << std::setw(5) << std::setfill('0') << info.timeStep.first
            << info.extension;

        const std::string fullPath = oss.str();

        std::unique_ptr<kvs::ObjectBase> object;

        switch( info.format )
        {
        case Unknown:
        case ClientServerPointObject:
        case InsituServerPointObject:
        case ServerGlyphObject:
            return false; // 生成不可の場合は早期リターン

        case PointObjectKVSML:
        case PointObjectLAS:
        case PointObjectPTS:
            object = std::make_unique<kvs::PointImporter>( fullPath );
            break;

        case PolygonObjectKVSML:
            object = std::make_unique<kvs::PolygonImporter>( fullPath );
            break;
        case PolygonObjectSTL:
            if( requireLocalImport )
            {
                // STL の変換成功時は PolygonImporter の成功フラグが設定されないため、ファイルの読み込み結果を確認する。
                const kvs::Stl stl( fullPath );
                if( stl.isSuccess() ) object = std::make_unique<kvs::PolygonImporter>( &stl );
            }
            else
            {
                object = std::make_unique<kvs::PolygonImporter>( fullPath );
            }
            break;
#ifdef ASSIMP
        case PolygonObject3DS:
        case PolygonObjectFBX:
            object = std::make_unique<kvs::TexturedPolygonImporter>( fullPath );
            break;
#endif
        case LineObjectKVSML:
            object = std::make_unique<kvs::LineImporter>( fullPath );
            break;

        default:
            return false; // 未対応フォーマットは何もしない
        }

        const bool checkImporter = requireLocalImport && info.format != PolygonObjectSTL;
        const auto* importer = checkImporter ? dynamic_cast<const kvs::ImporterBase*>( object.get() ) : nullptr;
        if( !object || ( checkImporter && ( !importer || !importer->isSuccess() ) ) )
        {
            std::cerr << "Failed to load object: " << fullPath << std::endl;
            return false;
        }

        info.minObjectCoord     = object->minObjectCoord();
        info.maxObjectCoord     = object->maxObjectCoord();
        info.minExternalCoord   = object->minExternalCoord();
        info.maxExternalCoord   = object->maxExternalCoord();
        return true;
    }
};

#endif // OBJECTINFOEXTRACTOR_H
