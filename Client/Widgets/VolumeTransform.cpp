#include "VolumeTransform.h"
#include "ui_VolumeTransform.h"

#include <cmath>

VolumeTransform::VolumeTransform( kvs::qt::jaea::Screen* screen, QWidget *parent )
    : QDockWidget( parent )
    , ui( new Ui::VolumeTransform )
    , m_screen( screen )
{
    ui->setupUi( this );
    connect( ui->applyPushButton, &QPushButton::clicked, this, &VolumeTransform::onApply );
}

VolumeTransform::~VolumeTransform()
{
    delete ui;
}

void VolumeTransform::onLoadParameter( const QString& filePath )
{
    qDebug() << __FILE__ << ":" << __func__ << ":" << filePath;
}

void VolumeTransform::onSaveParameter( const QString& filePath )
{
    qDebug() << __FILE__ << ":" << __func__ << ":" << filePath;
}

// 全項目を検証してから GUI と描画に適用し、読み戻した設定を返す。
// 入力がコントロールの範囲や精度に収まらない場合は、設定を変更せず空の値を返す。
std::optional<VolumeTransform::Settings> VolumeTransform::applySettings( const Settings& settings )
{
    const struct
    {
        QDoubleSpinBox* spinBox;
        double value;
    } fields[] = {
        { ui->translationXAxisDoubleSpinBox, settings.translation.x() },
        { ui->translationYAxisDoubleSpinBox, settings.translation.y() },
        { ui->translationZAxisDoubleSpinBox, settings.translation.z() },
        { ui->scaleDoubleSpinBox, settings.scale },
        { ui->rotationXAxisDoubleSpinBox, settings.rotation.x() },
        { ui->rotationYAxisDoubleSpinBox, settings.rotation.y() },
        { ui->rotationZAxisDoubleSpinBox, settings.rotation.z() }
    };
    for( const auto& field : fields )
    {
        const auto* spinBox = field.spinBox;
        const auto value = field.value;
        if( !std::isfinite( value ) || value < spinBox->minimum() || value > spinBox->maximum() ||
            QString::number( value, 'f', spinBox->decimals() ).toDouble() != value )
        {
            return std::nullopt;
        }
    }
    for( const auto& field : fields )
    {
        field.spinBox->setValue( field.value );
    }

    onApply();
    return Settings{
        kvs::Vec3d( ui->translationXAxisDoubleSpinBox->value(),
                    ui->translationYAxisDoubleSpinBox->value(),
                    ui->translationZAxisDoubleSpinBox->value() ),
        ui->scaleDoubleSpinBox->value(),
        kvs::Vec3d( ui->rotationXAxisDoubleSpinBox->value(),
                    ui->rotationYAxisDoubleSpinBox->value(),
                    ui->rotationZAxisDoubleSpinBox->value() )
    };
}

void VolumeTransform::onApply()
{
    m_screen->reset();
    emit updateTranslation();

    m_screen->scene()->objectManager()->translate( kvs::Vec3f(
        ui->translationXAxisDoubleSpinBox->value(),
        ui->translationYAxisDoubleSpinBox->value(),
        ui->translationZAxisDoubleSpinBox->value()
        ) );

    m_screen->scene()->objectManager()->scale( kvs::Vec3f(
        ui->scaleDoubleSpinBox->value(),
        ui->scaleDoubleSpinBox->value(),
        ui->scaleDoubleSpinBox->value() ) );

    m_screen->scene()->objectManager()->rotate( kvs::RPYRotationMatrix33<float>(
        ui->rotationZAxisDoubleSpinBox->value(),
        ui->rotationYAxisDoubleSpinBox->value(),
        ui->rotationXAxisDoubleSpinBox->value()
        ) );

    m_screen->update();
}
