#include "AnimationControl.h"
#include "ui_AnimationControl.h"

#include <QFileDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QDataStream>
#include <QDebug>
#include <QCoreApplication>

namespace
{
// 補間区間の端点を共有し、キーフレームが 2 件以上のときの総フレーム数を返す。
qint64 CalcTotalAnimationFramesInclusiveEnds( qsizetype keyframes, int interp )
{
    if ( keyframes < 2 ) return 0;
    if ( interp <= 0 ) return 0;

    return 1 + qint64( keyframes - 1 ) * interp;
}

// 画像ファイルのベース名にパスの区切りや改行などが含まれていないことを確認する。
bool IsCaptureBaseName( const QString& name )
{
    return !name.contains( '/' ) && !name.contains( '\\' ) && !name.contains( ':' )
        && !name.contains( QChar::Null ) && !name.contains( '\r' ) && !name.contains( '\n' );
}

// ビューにキーフレームの平行移動・拡大縮小・回転を適用する。
void ApplyXform( kvs::qt::jaea::Screen* screen, const kvs::Xform& xf )
{
    screen->scene()->reset();
    screen->scene()->objectManager()->translate( xf.translation() );
    screen->scene()->objectManager()->scale( xf.scaling() );
    screen->scene()->objectManager()->rotate( xf.rotation() );
}
}

AnimationControl::AnimationControl( kvs::qt::jaea::Screen* screen, QWidget *parent )
    : QDockWidget( parent )
    , ui( new Ui::AnimationControl )
    , m_screen( screen )
    , m_animation_timer( new QTimer( this ) )
{
    ui->setupUi( this );

    ui->captureComboBox->addItem( "On", QVariant( true ) );
    ui->captureComboBox->addItem( "Off", QVariant( false ) );
    ui->captureComboBox->setCurrentIndex( 1 );

    connect( ui->interpolationSpinBox, &QSpinBox::valueChanged, this, &AnimationControl::updateFrameCounts );
    m_animation_timer->setInterval( 33 );
    connect( m_animation_timer, &QTimer::timeout, this, &AnimationControl::advancePlayback );
}

AnimationControl::~AnimationControl()
{
    delete ui;
}

// Image Capture の現在の ON/OFF を返す。
bool AnimationControl::imageCaptureEnabled() const
{
    return ui->captureComboBox->currentData().toBool();
}

// Image Capture に表示されているファイルのベース名を返す。
QString AnimationControl::imageFileName() const
{
    return ui->imageFileLineEdit->text();
}

// ベース名を検証し、Image Capture の ON/OFF とファイル名を設定する。
bool AnimationControl::setImageCapture( bool enabled, const QString& fileName )
{
    if( !IsCaptureBaseName( fileName ) || fileName.size() > ui->imageFileLineEdit->maxLength() ) return false;

    ui->captureComboBox->setCurrentIndex( ui->captureComboBox->findData( enabled ) );
    ui->imageFileLineEdit->setText( fileName );
    return true;
}

// Interpolation の現在値を返す。
int AnimationControl::interpolation() const
{
    return ui->interpolationSpinBox->value();
}

// UI の許容範囲に入る Interpolation を適用する。
bool AnimationControl::setInterpolation( int value )
{
    if( value < ui->interpolationSpinBox->minimum() || value > ui->interpolationSpinBox->maximum() ) return false;

    ui->interpolationSpinBox->setValue( value );
    return true;
}

// メモリ上のキーフレームの件数を返す。
qsizetype AnimationControl::totalKeyFrames() const
{
    return m_xforms.size();
}

// 現在のキーフレーム一覧と Interpolation に基づく総フレーム数を返す。
qint64 AnimationControl::totalAnimationFrames() const
{
    return CalcTotalAnimationFramesInclusiveEnds( totalKeyFrames(), interpolation() );
}

void AnimationControl::onAddKeyFrameAdd( kvs::Xform xform )
{
    m_xforms.push_back( xform );

    updateFrameCounts();
}

void AnimationControl::onRemoveLastKeyFrame()
{
    if( m_xforms.size() >= 1 )
    {
        m_xforms.pop_back();
    }

    updateFrameCounts();
}

void AnimationControl::onClearKeyFrame()
{
    m_xforms.clear();
    updateFrameCounts();
}

// アニメーションが再生中かどうかを返す。
bool AnimationControl::isPlaying() const
{
    return m_animation_timer->isActive();
}

void AnimationControl::onPlayKeyFrame()
{
    const QString error = togglePlayback();
    if( !error.isEmpty() ) qWarning().noquote() << error;
}

// 再生中なら停止し、停止中なら現在のキーフレームと設定で再生を開始する。失敗時はエラーを返す。
QString AnimationControl::togglePlayback()
{
    if( isPlaying() )
    {
        stopPlayback();
        return {};
    }

    const qint64 frameCount = totalAnimationFrames();
    if( frameCount == 0 ) return QStringLiteral( "Insufficient keyframes for animation." );

    if( imageCaptureEnabled() )
    {
        const QString baseName = imageFileName();
        if( !IsCaptureBaseName( baseName ) )
            return QStringLiteral( "Image File Name must be a base name without a path." );
        m_capture_path_prefix = QDir( QCoreApplication::applicationDirPath() ).filePath( baseName + '_' );
    }

    m_playback_xforms = m_xforms;
    m_playback_interpolation = interpolation();
    m_playback_frame = 0;
    m_playback_frame_count = frameCount;
    m_animation_timer->start();
    return {};
}

// 先頭または補間済みの変換を適用し、このフレームを描画して必要なら連番画像を保存する。
void AnimationControl::advancePlayback()
{
    if( m_playback_frame == 0 )
    {
        ApplyXform( m_screen, m_playback_xforms.front() );
    }
    else
    {
        const qint64 previousFrame = m_playback_frame - 1;
        const qsizetype segment = previousFrame / m_playback_interpolation;
        const int step = previousFrame % m_playback_interpolation + 1;
        ApplyXform( m_screen, InterpolateXform( step, m_playback_interpolation,
                                               m_playback_xforms[segment], m_playback_xforms[segment + 1] ) );
    }

    // 描画を後続のイベントに委ねず、現在のフレームを反映してから画像を取得する。
    m_screen->repaint();
    if( !m_capture_path_prefix.isEmpty() )
    {
        const QString frameNumber = QString::number( m_playback_frame + 1 ).rightJustified( 6, '0' );
        const QString filePath = m_capture_path_prefix + frameNumber + ".bmp";
        if( !m_screen->grabFramebuffer().save( filePath ) )
            qWarning() << "Could not save animation frame:" << filePath;
    }

    if( ++m_playback_frame == m_playback_frame_count ) stopPlayback();
}

// 現在の再生を終了し、再生開始時に保持したキーフレームと画像出力先を解放する。
void AnimationControl::stopPlayback()
{
    m_animation_timer->stop();
    m_playback_xforms.clear();
    m_capture_path_prefix.clear();
}

void AnimationControl::onLoadKeyFrameFile()
{
    const QString file_name = QFileDialog::getOpenFileName( this, "Load Keyframes", QDir::currentPath(), "Binary Files (*.anim)" );
    if( file_name.isEmpty() )
        return;

    const QString error = loadKeyFrames( file_name );
    if( !error.isEmpty() ) qWarning().noquote() << error;
}

// .anim ファイルを一時領域に読み取り、全件成功後に一覧と件数表示を更新する。失敗時はエラーを返す。
QString AnimationControl::loadKeyFrames( const QString& filePath )
{
    QFile file( filePath );
    if( !QFileInfo( file ).isFile() || !file.open( QIODevice::ReadOnly ) )
        return QStringLiteral( "Could not open animation file for reading: %1" ).arg( filePath );

    QVector<kvs::Xform> xforms;
    QDataStream in( &file );
    while( !in.atEnd() )
    {
        float translation_x, translation_y, translation_z;
        float scaling_x, scaling_y, scaling_z;
        float rotation_0, rotation_1, rotation_2,
            rotation_3, rotation_4, rotation_5,
            rotation_6, rotation_7, rotation_8;

        in >> translation_x >> translation_y >> translation_z
            >> scaling_x >> scaling_y >> scaling_z
            >> rotation_0 >> rotation_1 >> rotation_2
            >> rotation_3 >> rotation_4 >> rotation_5
            >> rotation_6 >> rotation_7 >> rotation_8;

        if( in.status() != QDataStream::Ok )
            return QStringLiteral( "Could not read a complete keyframe from animation file: %1" ).arg( filePath );

        kvs::Xform xform(
            kvs::Vec3( translation_x, translation_y, translation_z ),
            kvs::Vec3( scaling_x, scaling_y, scaling_z ),
            kvs::Mat3(
                rotation_0, rotation_1, rotation_2,
                rotation_3, rotation_4, rotation_5,
                rotation_6, rotation_7, rotation_8 ) );

        xforms.push_back( xform );
    }

    if( file.error() != QFileDevice::NoError )
        return QStringLiteral( "Could not finish reading animation file: %1" ).arg( filePath );

    m_xforms.swap( xforms );
    updateFrameCounts();
    return {};
}

void AnimationControl::onSaveKeyFrameFile()
{
    const QString file_name = QFileDialog::getSaveFileName( this, "Save Keyframes", QDir::currentPath(), "Binary Files (*.anim)" );
    if( file_name.isEmpty() )
        return;

    QString savedPath;
    const QString error = saveKeyFrames( file_name, savedPath );
    if( !error.isEmpty() ) qWarning().noquote() << error;
}

// 既存の .anim 形式で全件を書き込み、確定した絶対パスを savedPath に返す。失敗時はエラーを返す。
QString AnimationControl::saveKeyFrames( const QString& filePath, QString& savedPath ) const
{
    QString path = QFileInfo( filePath ).absoluteFilePath();
    if( !path.endsWith( ".anim", Qt::CaseInsensitive ) ) path += ".anim";

    QSaveFile file( path );
    if( !file.open( QIODevice::WriteOnly ) )
        return QStringLiteral( "Could not open animation file for writing: %1" ).arg( path );

    QDataStream out( &file );
    for( const kvs::Xform& xform : m_xforms )
    {
        out << xform.translation().x()
            << xform.translation().y()
            << xform.translation().z()
            << xform.scaling().x()
            << xform.scaling().y()
            << xform.scaling().z()
            << xform.rotation()[0].x()
            << xform.rotation()[0].y()
            << xform.rotation()[0].z()
            << xform.rotation()[1].x()
            << xform.rotation()[1].y()
            << xform.rotation()[1].z()
            << xform.rotation()[2].x()
            << xform.rotation()[2].y()
            << xform.rotation()[2].z();
    }
    if( out.status() != QDataStream::Ok )
        return QStringLiteral( "Could not write animation file: %1" ).arg( path );
    if( !file.commit() )
        return QStringLiteral( "Could not commit animation file: %1" ).arg( path );
    if( !QFileInfo( path ).isFile() )
        return QStringLiteral( "Could not verify the saved animation file: %1" ).arg( path );

    savedPath = path;
    return {};
}

void AnimationControl::onLoadParameter( const QString& filePath )
{
    qDebug() << __FILE__ << ":" << __func__ << ":" << filePath;
}

void AnimationControl::onSaveParameter( const QString& filePath )
{
    qDebug() << __FILE__ << ":" << __func__ << ":" << filePath;
}

kvs::Xform AnimationControl::InterpolateXform( const int interp_step, const int num_frame, const kvs::Xform& start, const kvs::Xform& end )
{
    float delta = 1.0f / ( float )num_frame;
    float t = delta * ( float )interp_step;

    kvs::Matrix33f rotation_0( start.rotation() );
    kvs::Vector3f translation_0( start.translation() );
    kvs::Vector3f scaling_0( start.scaling() );

    kvs::Matrix33f rotation_1( end.rotation() );
    kvs::Vector3f translation_1( end.translation() );
    kvs::Vector3f scaling_1( end.scaling() );

    kvs::Quaternion q_0 = RtoQ( rotation_0 );
    kvs::Quaternion q_1 = RtoQ( rotation_1 );
    kvs::Quaternion q =
        kvs::Quaternion::SphericalLinearInterpolation( q_0, q_1, t, true, true );

    kvs::Matrix33f rotation = q.toMatrix();

    kvs::Vector3f translation = translation_1 * t + translation_0 * ( 1 - t );
    kvs::Vector3f scaling = scaling_1 * t + scaling_0 * ( 1 - t );

    kvs::Xform xform( translation, scaling, rotation );
    return xform;
}

kvs::Quaternion AnimationControl::RtoQ( const kvs::Matrix33f& R )
{
    float r11 = R[0][0];
    float r12 = R[0][1];
    float r13 = R[0][2];
    float r21 = R[1][0];
    float r22 = R[1][1];
    float r23 = R[1][2];
    float r31 = R[2][0];
    float r32 = R[2][1];
    float r33 = R[2][2];

    float q0 = ( r11 + r22 + r33 + 1.0f ) / 4.0f;
    float q1 = ( r11 - r22 - r33 + 1.0f ) / 4.0f;
    float q2 = ( -r11 + r22 - r33 + 1.0f ) / 4.0f;
    float q3 = ( -r11 - r22 + r33 + 1.0f ) / 4.0f;
    if ( q0 < 0.0f ) q0 = 0.0f;
    if ( q1 < 0.0f ) q1 = 0.0f;
    if ( q2 < 0.0f ) q2 = 0.0f;
    if ( q3 < 0.0f ) q3 = 0.0f;
    q0 = sqrt( q0 );
    q1 = sqrt( q1 );
    q2 = sqrt( q2 );
    q3 = sqrt( q3 );
    if ( q0 >= q1 && q0 >= q2 && q0 >= q3 )
    {
        q0 *= +1.0f;
        q1 *= Sign( r32 - r23 );
        q2 *= Sign( r13 - r31 );
        q3 *= Sign( r21 - r12 );
    }
    else if ( q1 >= q0 && q1 >= q2 && q1 >= q3 )
    {
        q0 *= Sign( r32 - r23 );
        q1 *= +1.0f;
        q2 *= Sign( r21 + r12 );
        q3 *= Sign( r13 + r31 );
    }
    else if ( q2 >= q0 && q2 >= q1 && q2 >= q3 )
    {
        q0 *= Sign( r13 - r31 );
        q1 *= Sign( r21 + r12 );
        q2 *= +1.0f;
        q3 *= Sign( r32 + r23 );
    }
    else if ( q3 >= q0 && q3 >= q1 && q3 >= q2 )
    {
        q0 *= Sign( r21 - r12 );
        q1 *= Sign( r31 + r13 );
        q2 *= Sign( r32 + r23 );
        q3 *= +1.0f;
    }
    else
    {
        printf( "coding error\n" );
    }
    float r = Norm( q0, q1, q2, q3 );
    q0 /= r;
    q1 /= r;
    q2 /= r;
    q3 /= r;

    return kvs::Quaternion( q1, q2, q3, q0 );
}

float AnimationControl::Sign( const float x )
{
    return ( x >= 0.0f ) ? +1.0f : -1.0f;
}

float AnimationControl::Norm( const float a, const float b, const float c, const float d )
{
    return sqrt( a * a + b * b + c * c + d * d );
}

// キーフレーム数と総フレーム数を画面に反映する。
void AnimationControl::updateFrameCounts()
{
    ui->totalKeyFramesDisplayLabel->setText( QString::number( totalKeyFrames() ) );
    ui->totalAnimationFramesDisplayLabel->setText( QString::number( totalAnimationFrames() ) );
}
