#ifndef TOTALPARTICLESTOOLBAR_H
#define TOTALPARTICLESTOOLBAR_H

#include <QToolBar>
#include <QLabel>
#include <QHBoxLayout>

#include <kvs/IDManager>
#include <kvs/ParticleBasedRenderer>
#include <kvs/PointObject>
#include <kvs/RendererManager>
#include <kvs/StochasticRendererBase>
#include "Screen.h" // <kvs/qt/Screen>

class TotalParticlesToolBar : public QToolBar
{
    Q_OBJECT

public:
    explicit TotalParticlesToolBar( kvs::qt::jaea::Screen* screen, QWidget *parent = nullptr );
    ~TotalParticlesToolBar();

    // ツールバーに反映済みの粒子数を返す。
    qulonglong totalParticles() const { return m_total_particles; }

public slots:
    void onUpdateTotalParticles();
    void reset();

private:
    static constexpr const char* k_no_point_objects_text = "NO POINT OBJECTS";

    void setTotalParticles( qulonglong totalParticles );

    kvs::qt::jaea::Screen* m_screen = nullptr;
    qulonglong m_total_particles = 0;

    QLabel* m_total_particles_label;
    QLabel* m_total_particles_display;
};

#endif // TOTALPARTICLESTOOLBAR_H
