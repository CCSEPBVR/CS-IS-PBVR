#ifndef ANIMATIONCONTROL_H
#define ANIMATIONCONTROL_H

#include <QDockWidget>
#include <QFileDialog>
#include <QTimer>
#include <QVector>

#include "Screen.h" // <kvs/qt/Screen>

namespace Ui
{
class AnimationControl;
}

class AnimationControl : public QDockWidget
{
    Q_OBJECT

public:
    explicit AnimationControl( kvs::qt::jaea::Screen* screen, QWidget *parent );
    ~AnimationControl();

    bool imageCaptureEnabled() const;
    QString imageFileName() const;
    bool setImageCapture( bool enabled, const QString& fileName );
    int interpolation() const;
    bool setInterpolation( int value );
    qsizetype totalKeyFrames() const;
    qint64 totalAnimationFrames() const;
    bool isPlaying() const;
    QString togglePlayback();
    QString loadKeyFrames( const QString& filePath );
    QString saveKeyFrames( const QString& filePath, QString& savedPath ) const;

public slots:
    void onAddKeyFrameAdd( kvs::Xform xform ); // x
    void onRemoveLastKeyFrame();               // d
    void onClearKeyFrame();                    // D
    void onPlayKeyFrame();                     // M
    void onLoadKeyFrameFile();                 // L
    void onSaveKeyFrameFile();                 // S

    void onLoadParameter( const QString& filePath ); // KPI
    void onSaveParameter( const QString& filePath ); // KPI

private:
    Ui::AnimationControl *ui;

    kvs::qt::jaea::Screen* m_screen = nullptr;
    QTimer* m_animation_timer;
    QVector<kvs::Xform> m_xforms;
    QVector<kvs::Xform> m_playback_xforms;
    int m_playback_interpolation = 0;
    qint64 m_playback_frame = 0;
    qint64 m_playback_frame_count = 0;
    QString m_capture_path_prefix;

    void advancePlayback();
    void stopPlayback();
    void updateFrameCounts();

    kvs::Xform InterpolateXform( const int interpolationStep, const int numberOfFrame, const kvs::Xform& start, const kvs::Xform& end );
    kvs::Quaternion RtoQ( const kvs::Matrix33f& R );
    float Sign( const float x );
    float Norm( const float a, const float b, const float c, const float d );
};

#endif // ANIMATIONCONTROL_H
