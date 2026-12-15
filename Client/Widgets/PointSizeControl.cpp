#include "PointSizeControl.h"
#include "ui_PointSizeControl.h"

#include <cmath>

PointSizeControl::PointSizeControl( kvs::qt::jaea::Screen* screen, QWidget *parent )
    : QDockWidget( parent )
    , ui( new Ui::PointSizeControl )
    , m_screen( screen )
{
    ui->setupUi( this );
    connect( ui->pointSizeDoubleSpinBox, &QDoubleSpinBox::valueChanged, this, &PointSizeControl::onPointSizeValueChanged );
}

PointSizeControl::~PointSizeControl()
{
    delete ui;
}

// 指定値を登録済みの点群に適用し、ウィジェットから読み戻した値を返す。
// 範囲外または表示精度で丸めが必要な場合は、設定を変更せず空の値を返す。
std::optional<double> PointSizeControl::applyPointSize( double pointSize )
{
    auto* spinBox = ui->pointSizeDoubleSpinBox;
    if( !std::isfinite( pointSize ) || pointSize < spinBox->minimum() || pointSize > spinBox->maximum() ||
        QString::number( pointSize, 'f', spinBox->decimals() ).toDouble() != pointSize )
    {
        return std::nullopt;
    }

    if( spinBox->value() == pointSize )
    {
        // 同じ値では valueChanged が発生しないため、現在の登録対象へ明示的に適用する。
        onPointSizeValueChanged();
    }
    else
    {
        spinBox->setValue( pointSize );
    }
    return spinBox->value();
}

void PointSizeControl::onLoadParameter( const QString& filePath )
{
    qDebug() << __FILE__ << ":" << __func__ << ":" << filePath;
}

void PointSizeControl::onSaveParameter( const QString& filePath )
{
    qDebug() << __FILE__ << ":" << __func__ << ":" << filePath;
}

void PointSizeControl::onPointSizeValueChanged()
{
    // NOTE:この処理はPlot Over Line機能(VRを含む)で使用している始点,終点のポイントオブジェクトには影響しません
    // kvs::glsl::ParticleBasedRendererを使用して表示しているもののみ影響します
    const auto displayPointSize = ui->pointSizeDoubleSpinBox->value();
    const int size = m_screen->scene()->IDManager()->size();

    for( int index = 0; index < size; ++index )
    {
        const auto id = m_screen->scene()->IDManager()->id( index );
        auto* object = m_screen->scene()->objectManager()->object( id.first );
        auto* rendererBase = m_screen->scene()->rendererManager()->renderer( id.second );

        if( !object || !rendererBase ) { continue; }

        auto* pointObject = dynamic_cast<kvs::PointObject*>( object );
        if( !pointObject ) { continue; }

        auto* stochastic = dynamic_cast<kvs::StochasticRendererBase*>( rendererBase );
        if( !stochastic ) { continue; }

        auto* particle = dynamic_cast<kvs::glsl::ParticleBasedRenderer*>( stochastic );
        if( !particle ) { continue; }

        particle->setDisplayPointSize( displayPointSize );
    }

    m_screen->update();
}
