#ifndef SHADINGCONTROL_H
#define SHADINGCONTROL_H

#include <QDockWidget>
#include <QButtonGroup>

#include <kvs/IDManager>
#include <kvs/ParticleBasedRenderer>
#include <kvs/RendererManager>
#include <kvs/StochasticPolygonRenderer>
#include <kvs/StochasticRendererBase>
#include <kvs/StochasticTexturedPolygonRenderer>
#include "Screen.h" // <kvs/qt/Screen>

// FIXME:lasフォーマットのオブジェクトにシェーディングは必要ありません
namespace Ui
{
class ShadingControl;
}

class ShadingControl : public QDockWidget
{
    Q_OBJECT

public:
    enum class Type { Unshaded, Lambert, Phong, BlinnPhong };

    struct Settings
    {
        Type type;
        double ambient;
        double diffuse;
        double specular;
        double shininess;
    };

    explicit ShadingControl( kvs::qt::jaea::Screen*, QWidget *parent = nullptr );
    ~ShadingControl();

    Settings settings() const;
    bool applySettings( const Settings& settings );

public slots:
    void onShading( kvs::RendererBase* rendererBase );
    void onLoadParameter( const QString& filePath ); // KPI
    void onSaveParameter( const QString& filePath ); // KPI

private:
    Ui::ShadingControl *ui;
    QButtonGroup* m_type_buttons;

    kvs::qt::jaea::Screen* m_screen = nullptr;

private slots:
    void onChangedShadingParameter();
};

#endif // SHADINGCONTROL_H
