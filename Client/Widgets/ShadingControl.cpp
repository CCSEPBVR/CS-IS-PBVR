#include "ShadingControl.h"
#include "ui_ShadingControl.h"
#include <QSignalBlocker>
#include <cmath>
#include <utility>

ShadingControl::ShadingControl( kvs::qt::jaea::Screen* screen, QWidget *parent )
    : QDockWidget( parent )
    , ui( new Ui::ShadingControl )
    , m_type_buttons( new QButtonGroup( this ) )
    , m_screen( screen )
{
    ui->setupUi( this );

    m_type_buttons->addButton( ui->noneRadioButton, int( Type::Unshaded ) );
    m_type_buttons->addButton( ui->phongRadioButton, int( Type::Phong ) );
    m_type_buttons->addButton( ui->lambertRadioButton, int( Type::Lambert ) );
    m_type_buttons->addButton( ui->blinnPhongRadioButton, int( Type::BlinnPhong ) );

    connect( m_type_buttons, SIGNAL( buttonClicked( QAbstractButton* ) ), this, SLOT( onChangedShadingParameter() ) );
    connect( ui->AmbientDoubleSpinBox  , &QDoubleSpinBox::valueChanged, this, &ShadingControl::onChangedShadingParameter );
    connect( ui->DiffuseDoubleSpinBox  , &QDoubleSpinBox::valueChanged, this, &ShadingControl::onChangedShadingParameter );
    connect( ui->SpecularDoubleSpinBox , &QDoubleSpinBox::valueChanged, this, &ShadingControl::onChangedShadingParameter );
    connect( ui->ShininessDoubleSpinBox, &QDoubleSpinBox::valueChanged, this, &ShadingControl::onChangedShadingParameter );
}

ShadingControl::~ShadingControl()
{
    delete ui;
}

// GUI で選択中の方式と、各入力欄に保持されている係数を返す。
ShadingControl::Settings ShadingControl::settings() const
{
    return {
        static_cast<Type>( m_type_buttons->checkedId() ),
        ui->AmbientDoubleSpinBox->value(),
        ui->DiffuseDoubleSpinBox->value(),
        ui->SpecularDoubleSpinBox->value(),
        ui->ShininessDoubleSpinBox->value()
    };
}

// 全項目を GUI の許容範囲と精度で検証し、設定と描画を一括で更新する。
bool ShadingControl::applySettings( const Settings& settings )
{
    auto* button = m_type_buttons->button( int( settings.type ) );
    if( !button ) { return false; }

    const std::pair<QDoubleSpinBox*, double> parameters[] = {
        { ui->AmbientDoubleSpinBox, settings.ambient },
        { ui->DiffuseDoubleSpinBox, settings.diffuse },
        { ui->SpecularDoubleSpinBox, settings.specular },
        { ui->ShininessDoubleSpinBox, settings.shininess }
    };
    for( const auto& [spinBox, value] : parameters )
    {
        if( !std::isfinite( value ) || value < spinBox->minimum() || value > spinBox->maximum() ||
            QString::number( value, 'f', spinBox->decimals() ).toDouble() != value )
        {
            return false;
        }
    }

    button->setChecked( true );
    for( const auto& [spinBox, value] : parameters )
    {
        const QSignalBlocker blocker( spinBox );
        spinBox->setValue( value );
    }
    onChangedShadingParameter();
    return true;
}

void ShadingControl::onShading( kvs::RendererBase* rendererBase )
{
    auto* stochastic = dynamic_cast<kvs::StochasticRendererBase*>( rendererBase );
    if( !stochastic ) { return; }

    const float ambient   = static_cast<float>( ui->AmbientDoubleSpinBox->value() );
    const float diffuse   = static_cast<float>( ui->DiffuseDoubleSpinBox->value() );
    const float specular  = static_cast<float>( ui->SpecularDoubleSpinBox->value() );
    const float shininess = static_cast<float>( ui->ShininessDoubleSpinBox->value() );

    auto applyShader = [&]( auto* r )
    {
        if( ui->noneRadioButton->isChecked() )
        {
            r->setShader( kvs::Shader::Lambert( 1, 0 ) );
        }
        else if( ui->phongRadioButton->isChecked() )
        {
            r->setShader( kvs::Shader::Phong( ambient, diffuse, specular, shininess ) );
        }
        else if ( ui->lambertRadioButton->isChecked() )
        {
            r->setShader( kvs::Shader::Lambert( ambient, diffuse ) );
        }
        else if( ui->blinnPhongRadioButton->isChecked() )
        {
            r->setShader( kvs::Shader::BlinnPhong( ambient, diffuse, specular, shininess ) );
        }
    };

    if( auto* polygon = dynamic_cast<kvs::StochasticPolygonRenderer*>( stochastic ) )
    {
        applyShader( polygon );
        return;
    }

    if( auto* particle = dynamic_cast<kvs::glsl::ParticleBasedRenderer*>( stochastic ) )
    {
        if ( !particle->isShuffleEnabled() ) { particle->enableShuffle(); }
        applyShader( particle );
        return;
    }

    if( auto* textured = dynamic_cast<kvs::StochasticTexturedPolygonRenderer*>( stochastic ) )
    {
        applyShader( textured );
        return;
    }
}

void ShadingControl::onLoadParameter( const QString& filePath )
{
    qDebug() << __FILE__ << ":" << __func__ << ":" << filePath;
}

void ShadingControl::onSaveParameter( const QString& filePath )
{
    qDebug() << __FILE__ << ":" << __func__ << ":" << filePath;
}

void ShadingControl::onChangedShadingParameter()
{
    const int size = m_screen->scene()->IDManager()->size();
    for( int index = 0; index < size; ++index )
    {
        auto id = m_screen->scene()->IDManager()->id( index );
        auto* rendererBase = m_screen->scene()->rendererManager()->renderer( id.second );
        if( rendererBase )
        {
            onShading( rendererBase );
        }
    }
    m_screen->update();
}
