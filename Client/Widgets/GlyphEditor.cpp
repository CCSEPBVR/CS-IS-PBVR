#include "GlyphEditor.h"
#include "ui_GlyphEditor.h"

#include <cmath>
#include <utility>
#include <QJsonArray>
#include <QJsonDocument>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QUuid>

GlyphEditor::GlyphEditor( WebSocketPair* websockets, QWidget *parent )
    : QDialog( parent )
    , ui( new Ui::GlyphEditor )
    , m_web_sockets( websockets )
    , m_is_operator( false )
{
    ui->setupUi( this );

    QStringList types;
    types << "Arrow" << "Diamond" << "Sphere";
    ui->typeComboBox->addItems( types );

    ui->sizeAreaScrollArea     ->setVerticalScrollBarPolicy( Qt::ScrollBarAlwaysOn );
    ui->colorDataAreaScrollArea->setVerticalScrollBarPolicy( Qt::ScrollBarAlwaysOn );

    // Direction
    connect( ui->direction1ComboBox, QOverload<int>::of( &QComboBox::currentIndexChanged ), this, &GlyphEditor::onDirectionComboBoxIndexChanged );
    connect( ui->direction2ComboBox, QOverload<int>::of( &QComboBox::currentIndexChanged ), this, &GlyphEditor::onDirectionComboBoxIndexChanged );
    connect( ui->direction3ComboBox, QOverload<int>::of( &QComboBox::currentIndexChanged ), this, &GlyphEditor::onDirectionComboBoxIndexChanged );

    // Size
    connect( ui->sizeConstantRadioButton        , &QRadioButton::clicked    , this, &GlyphEditor::onSizeUiState );
    connect( ui->sizeVariableArrayRadioButton   , &QRadioButton::clicked    , this, &GlyphEditor::onSizeUiState );
    connect( ui->sizeNumberOfVariablesSpinBox   , &QSpinBox::valueChanged   , this, &GlyphEditor::onSizeNumberOfVariableValueChanged );

    // ColorMap
    connect( ui->editColorMapPushButton, &QPushButton::clicked, this, &GlyphEditor::onColorMapEditorClicked );

    // ColorData
    connect( ui->colorDataConstantRadioButton       , &QRadioButton::clicked    , this, &GlyphEditor::onColorDataUiState );
    connect( ui->colorDataVariableArrayRadioButton  , &QRadioButton::clicked    , this, &GlyphEditor::onColorDataUiState );
    connect( ui->colorDataNumberOfVariablesSpinBox  , &QSpinBox::valueChanged   , this, &GlyphEditor::onColorDataNumberOfVariableValueChanged );

    connect( ui->applyPushButton, &QPushButton::clicked, this, &GlyphEditor::onApply );
}

GlyphEditor::~GlyphEditor()
{
    delete ui;
}

void GlyphEditor::reset()
{
    invalidateSettings();
    m_variable_list.clear();
}

// 以前のデータセットを基準とする設定と Apply 待機を破棄する。
void GlyphEditor::invalidateSettings()
{
    cancelMCPApply( false );
    m_has_last_snap_shot = false;
    m_has_initial_settings = false;
    m_apply_uncertain = false;
    m_wire_settings = {};
    emit glyphSettingsInvalidated();
}

void GlyphEditor::onOperatorStateUpdate( const bool operatorState )
{
    m_is_operator = operatorState;

    if( m_color_map_editor.isVisible() ) m_color_map_editor.close();

    ui->typeComboBox                     ->setEnabled( m_is_operator );
    ui->scaleFactorDoubleSpinBox         ->setEnabled( m_is_operator );

    ui->direction1ComboBox               ->setEnabled( m_is_operator );
    ui->direction2ComboBox               ->setEnabled( m_is_operator );
    ui->direction3ComboBox               ->setEnabled( m_is_operator );

    ui->sizeConstantRadioButton          ->setEnabled( m_is_operator );
    ui->sizeVariableArrayRadioButton     ->setEnabled( m_is_operator );
    ui->sizeNumberOfVariablesSpinBox     ->setEnabled( m_is_operator );
    for( int i = 0; i < ui->sizeVariableGridLayout->count(); ++i )
    {
        if( QLayoutItem* item = ui->sizeVariableGridLayout->itemAt( i ) )
        {
            if( QWidget* w = item->widget() )
            {
                if( auto comboBox = qobject_cast<QComboBox*>( w ) )
                    comboBox->setEnabled( m_is_operator );
            }
        }
    }

    ui->uniformRadioButton               ->setEnabled( m_is_operator );
    ui->allPointsRadioButton             ->setEnabled( m_is_operator );
    ui->everyNthPointRadioButton         ->setEnabled( m_is_operator );

    ui->numberOfSamplePointsSpinBox      ->setEnabled( m_is_operator );
    ui->seedSpinBox                      ->setEnabled( m_is_operator );
    ui->strideSpinBox                    ->setEnabled( m_is_operator );

    ui->editColorMapPushButton           ->setEnabled( m_is_operator );

    ui->colorDataConstantRadioButton     ->setEnabled( m_is_operator );
    ui->colorDataVariableArrayRadioButton->setEnabled( m_is_operator );
    ui->colorDataNumberOfVariablesSpinBox->setEnabled( m_is_operator );
    for( int i = 0; i < ui->colorDataVariableGridLayout->count(); ++i )
    {
        if( QLayoutItem* item = ui->colorDataVariableGridLayout->itemAt( i ) )
        {
            if( QWidget* w = item->widget() )
            {
                if( auto comboBox = qobject_cast<QComboBox*>( w ) )
                    comboBox->setEnabled( m_is_operator );
            }
        }
    }

    ui->applyPushButton                  ->setEnabled( m_is_operator );
}

void GlyphEditor::onUpdateNumberOfVector( const int numberOfVector )
{
    reset();
    if( numberOfVector < 3 ) { return; }
    for( int i = 0; i < numberOfVector; ++i )
    {
        const QString variableName = QString( "q%1" ).arg( i + 1 );
        m_variable_list << variableName;
    }

    ui->direction1ComboBox->clear();
    ui->direction2ComboBox->clear();
    ui->direction3ComboBox->clear();

    ui->direction1ComboBox->addItems( m_variable_list );
    ui->direction2ComboBox->addItems( m_variable_list );
    ui->direction3ComboBox->addItems( m_variable_list );

    ui->sizeNumberOfVariablesSpinBox      ->setMaximum( numberOfVector );
    ui->colorDataNumberOfVariablesSpinBox ->setMaximum( numberOfVector );
    for( auto* grid : { ui->sizeVariableGridLayout, ui->colorDataVariableGridLayout } )
    {
        for( int i = 0; i < grid->count(); ++i )
        {
            if( auto* combo = qobject_cast<QComboBox*>( grid->itemAt( i )->widget() ) )
            {
                combo->clear();
                combo->addItems( m_variable_list );
            }
        }
    }
}

// 受信した設定値を GUI に反映する。
void GlyphEditor::applyUiPayload( const QJsonObject& payload )
{
    const auto kType                 = QString::fromUtf8( Protocol::Key::Type );
    const auto kScaleFactor          = QString::fromUtf8( Protocol::Key::ScaleFactor );
    const auto kDirection1           = QString::fromUtf8( Protocol::Key::Direction1 );
    const auto kDirection2           = QString::fromUtf8( Protocol::Key::Direction2 );
    const auto kDirection3           = QString::fromUtf8( Protocol::Key::Direction3 );
    const auto kSizeMode             = QString::fromUtf8( Protocol::Key::SizeMode );
    const auto kSizeVariables        = QString::fromUtf8( Protocol::Key::SizeVariables );
    const auto kDistributionMode     = QString::fromUtf8( Protocol::Key::DistributionMode );
    const auto kNumberOfSamplePoints = QString::fromUtf8( Protocol::Key::NumberOfSamplePoints );
    const auto kSeed                 = QString::fromUtf8( Protocol::Key::Seed );
    const auto kStride               = QString::fromUtf8( Protocol::Key::Stride );
    const auto kColorMap             = QString::fromUtf8( Protocol::Key::ColorMap );
    const auto kColorDataMode        = QString::fromUtf8( Protocol::Key::ColorDataMode );
    const auto kColorDataVariables   = QString::fromUtf8( Protocol::Key::ColorDataVariables );

    // Type
    if( payload.contains( kType ) )
    {
        ui->typeComboBox->setCurrentIndex( payload.value( kType ).toInt() );
    }

    // ScaleFactor
    if( payload.contains( kScaleFactor ) )
    {
        ui->scaleFactorDoubleSpinBox->setValue( payload.value( kScaleFactor ).toDouble() );
    }

    // Direction
    if( payload.contains( kDirection1 ) )
    {
        ui->direction1ComboBox->setCurrentIndex( payload.value( kDirection1 ).toInt() );
    }

    if( payload.contains( kDirection2 ) )
    {
        ui->direction2ComboBox->setCurrentIndex( payload.value( kDirection2 ).toInt() );
    }

    if( payload.contains( kDirection3 ) )
    {
        ui->direction3ComboBox->setCurrentIndex( payload.value( kDirection3 ).toInt() );
    }

    // SizeMode
    if( payload.contains( kSizeMode ) )
    {
        const int rawSizeMode = payload.value( kSizeMode ).toInt();
        const auto sizeDataMode = static_cast<GlyphParameter::DataMode>( rawSizeMode );

        ui->sizeConstantRadioButton     ->setChecked( sizeDataMode == GlyphParameter::DataMode::Constant );
        ui->sizeVariableArrayRadioButton->setChecked( sizeDataMode == GlyphParameter::DataMode::VariableArray );
    }

    // SizeVariables
    if( payload.contains( kSizeVariables ) && payload.value( kSizeVariables ).isArray() )
    {
        const QJsonArray sizeVariables = payload.value( kSizeVariables ).toArray();
        ui->sizeNumberOfVariablesSpinBox->setValue( sizeVariables.size() );

        int sizeComboIndex = 0;
        for( int i = 0; i < ui->sizeVariableGridLayout->count() && sizeComboIndex < sizeVariables.size(); ++i )
        {
            auto* item = ui->sizeVariableGridLayout->itemAt( i );
            if( !item ) continue;

            if( auto* comboBox = qobject_cast<QComboBox*>( item->widget() ) )
            {
                const QSignalBlocker b( comboBox );
                comboBox->setCurrentIndex( sizeVariables.at( sizeComboIndex ).toInt() );
                ++sizeComboIndex;
            }
        }
    }

    // Distribution
    if( payload.contains( kDistributionMode ) )
    {
        const auto distributionMode =
            static_cast<GlyphParameter::DistributionMode>( payload.value( kDistributionMode ).toInt() );

        ui->uniformRadioButton     ->setChecked( distributionMode == GlyphParameter::DistributionMode::UniformDistribution );
        ui->allPointsRadioButton   ->setChecked( distributionMode == GlyphParameter::DistributionMode::AllPoints );
        ui->everyNthPointRadioButton->setChecked( distributionMode == GlyphParameter::DistributionMode::EveryNthPoints );
    }

    if( payload.contains( kNumberOfSamplePoints ) )
    {
        ui->numberOfSamplePointsSpinBox->setValue( payload.value( kNumberOfSamplePoints ).toInt() );
    }
    if( payload.contains( kSeed ) )
    {
        ui->seedSpinBox->setValue( payload.value( kSeed ).toInt() );
    }
    if( payload.contains( kStride ) )
    {
        ui->strideSpinBox->setValue( payload.value( kStride ).toInt() );
    }

    // ColorMap
    if( payload.contains( kColorMap ) && payload.value( kColorMap ).isArray() )
    {
        const QJsonArray colorMapJson = payload.value( kColorMap ).toArray();
        QVector<QColor> colors;

        if( !colorMapJson.isEmpty() && colorMapJson.at(0).isObject() )
        {
            // 形式A: [{R,G,B}, ...]
            colors.reserve( colorMapJson.size() );
            for( const auto& c : colorMapJson )
            {
                const QJsonObject obj = c.toObject();
                const int r = obj.value( QString::fromUtf8( Protocol::Key::R ) ).toInt();
                const int g = obj.value( QString::fromUtf8( Protocol::Key::G ) ).toInt();
                const int b = obj.value( QString::fromUtf8( Protocol::Key::B ) ).toInt();
                colors.append( QColor( r, g, b ) );
            }
        }
        else
        {
            // 形式B: [r,g,b,r,g,b,...]
            const int n = colorMapJson.size() / 3;
            colors.reserve( n );
            for( int i = 0; i + 2 < colorMapJson.size(); i += 3 )
            {
                const int r = colorMapJson.at( i ).toInt();
                const int g = colorMapJson.at( i + 1 ).toInt();
                const int b = colorMapJson.at( i + 2 ).toInt();
                colors.append( QColor( r, g, b ) );
            }
        }

        ui->colorMap->setColors( colors );
    }

    // ColorDataMode
    if( payload.contains( kColorDataMode ) )
    {
        const int rawColorDataMode = payload.value( kColorDataMode ).toInt();
        const auto colorDataMode = static_cast<GlyphParameter::DataMode>( rawColorDataMode );

        ui->colorDataConstantRadioButton     ->setChecked( colorDataMode == GlyphParameter::DataMode::Constant );
        ui->colorDataVariableArrayRadioButton->setChecked( colorDataMode == GlyphParameter::DataMode::VariableArray );
    }

    // ColorDataVariables
    if( payload.contains( kColorDataVariables ) && payload.value( kColorDataVariables ).isArray() )
    {
        const QJsonArray colorDataVariables = payload.value( kColorDataVariables ).toArray();
        ui->colorDataNumberOfVariablesSpinBox->setValue( colorDataVariables.size() );

        int colorDataComboIndex = 0;
        for( int i = 0; i < ui->colorDataVariableGridLayout->count() && colorDataComboIndex < colorDataVariables.size(); ++i )
        {
            auto* item = ui->colorDataVariableGridLayout->itemAt( i );
            if( !item ) continue;

            if( auto* comboBox = qobject_cast<QComboBox*>( item->widget() ) )
            {
                const QSignalBlocker b( comboBox );
                comboBox->setCurrentIndex( colorDataVariables.at( colorDataComboIndex ).toInt() );
                ++colorDataComboIndex;
            }
        }
    }

}

void GlyphEditor::onLoadParameter( const QString& filePath )
{
    qDebug() << __FILE__ << ":" << __func__ << ":" << filePath;
}

void GlyphEditor::onSaveParameter( const QString& filePath )
{
    qDebug() << __FILE__ << ":" << __func__ << ":" << filePath;
}

bool GlyphEditor::fuzzyEqual( double a, double b )
{
    // 0付近も考慮した簡易版（必要なら閾値で調整してOK）
    const double diff = qAbs( a - b );
    const double scale = qMax( 1.0, qMax( qAbs( a ), qAbs( b ) ) );
    return diff <= 1e-12 * scale;
}

QVector<int> GlyphEditor::captureVariableIndicesFromGrid( const QGridLayout* grid, int count )
{
    QVector<int> out;
    out.reserve( count );

    for( int i = 0; i < count; ++i )
    {
        auto* item = grid->itemAtPosition( i, 1 );
        if( !item ) { out.push_back( 0 ); continue; }

        if( auto* combo = qobject_cast<QComboBox*>( item->widget() ) )
        {
            out.push_back( combo->currentIndex() );
        }
        else
        {
            out.push_back( 0 );
        }
    }

    return out;
}

GlyphEditor::GlyphUiSnapshot GlyphEditor::captureUiSnapshot() const
{
    GlyphUiSnapshot s;

    s.type = ui->typeComboBox->currentIndex();
    s.scaleFactor = ui->scaleFactorDoubleSpinBox->value();

    s.dir1 = ui->direction1ComboBox->currentIndex();
    s.dir2 = ui->direction2ComboBox->currentIndex();
    s.dir3 = ui->direction3ComboBox->currentIndex();

    s.sizeMode =
        ui->sizeConstantRadioButton->isChecked()
            ? GlyphParameter::DataMode::Constant
            : GlyphParameter::DataMode::VariableArray;

    {
        const int n = ui->sizeNumberOfVariablesSpinBox->value();
        s.sizeVariables = captureVariableIndicesFromGrid( ui->sizeVariableGridLayout, n );
    }

    if( ui->uniformRadioButton->isChecked() )
        s.distributionMode = GlyphParameter::DistributionMode::UniformDistribution;
    else if( ui->allPointsRadioButton->isChecked() )
        s.distributionMode = GlyphParameter::DistributionMode::AllPoints;
    else
        s.distributionMode = GlyphParameter::DistributionMode::EveryNthPoints;

    s.numberOfSamplePoints = ui->numberOfSamplePointsSpinBox->value();
    s.seed = ui->seedSpinBox->value();
    s.stride = ui->strideSpinBox->value();

    s.colorMap = ui->colorMap->getColors();

    s.colorDataMode =
        ui->colorDataConstantRadioButton->isChecked()
            ? GlyphParameter::DataMode::Constant
            : GlyphParameter::DataMode::VariableArray;

    {
        const int n = ui->colorDataNumberOfVariablesSpinBox->value();
        s.colorDataVariables = captureVariableIndicesFromGrid( ui->colorDataVariableGridLayout, n );
    }

    return s;
}

void GlyphEditor::updateUiEnableState( const bool isVariableArray, QGridLayout* gridLayout )
{
    const bool enabled = m_is_operator && isVariableArray;

    for( int i = 0; i < gridLayout->count(); ++i )
    {
        if( QLayoutItem* item = gridLayout->itemAt( i ) )
        {
            if( QWidget* w = item->widget() ) w->setEnabled( enabled );
        }
    }
}

void GlyphEditor::updateVariableGridLayout( QSpinBox* spinBox, QGridLayout* grid )
{
    const int newCount = spinBox->value();

    int currentCount = 0;
    for( ;; ++currentCount )
    {
        auto* item = grid->itemAtPosition( currentCount, 1 );
        if( !item || !qobject_cast<QComboBox*>( item->widget() ) ) break;
    }

    for( int i = currentCount; i < newCount; ++i )
    {
        auto* label = new QLabel( QStringLiteral( "Variable%1" ).arg( i + 1 ), this );

        auto* combo = new QComboBox( this );
        combo->addItems( m_variable_list );
        combo->setEnabled( m_is_operator );

        grid->addWidget( label, i, 0 );
        grid->addWidget( combo, i, 1 );
    }

    for( int i = currentCount - 1; i >= newCount; --i )
    {
        if( auto* item = grid->itemAtPosition( i, 0 ) )
        {
            if( QWidget* w = item->widget() ) delete w;
        }
        if( auto* item = grid->itemAtPosition( i, 1 ) )
        {
            if( QWidget* w = item->widget() ) delete w;
        }
    }
}


void GlyphEditor::onDirectionComboBoxIndexChanged()
{
    QList<QComboBox*> comboBoxes =
        {
            ui->direction1ComboBox,
            ui->direction2ComboBox,
            ui->direction3ComboBox
        };

    QSet<QString> used;

    for( QComboBox* combo : comboBoxes )
    {
        const QString value = combo->currentText();

        if( value.isEmpty() ) { continue; }

        if( used.contains( value ) )
        {
            for( const QString& candidate : m_variable_list )
            {
                if( !used.contains( candidate ) )
                {
                    combo->blockSignals( true );
                    combo->setCurrentIndex( combo->findText( candidate ) );
                    combo->blockSignals( false );
                    used.insert( candidate );
                    break;
                }
            }
        }
        else
        {
            used.insert( value );
        }
    }
}

void GlyphEditor::onSizeUiState()
{
    updateUiEnableState( ui->sizeVariableArrayRadioButton->isChecked(), ui->sizeVariableGridLayout );
}

void GlyphEditor::onSizeNumberOfVariableValueChanged()
{
    updateVariableGridLayout( ui->sizeNumberOfVariablesSpinBox, ui->sizeVariableGridLayout );
}

void GlyphEditor::onColorMapEditorClicked()
{
    const QScopedValueRollback<bool> editing( m_color_map_editing, true );
    ColorMapEditor colorMapEditor;
    colorMapEditor.adjustSize();
    colorMapEditor.setDefaultColorMap( ui->colorMap->getColors() );

    if( colorMapEditor.exec() == QDialog::Accepted )
    {
        ui->colorMap->setColors( colorMapEditor.getColorMap() );
    }
}

void GlyphEditor::onColorDataUiState()
{
    updateUiEnableState( ui->colorDataVariableArrayRadioButton->isChecked(), ui->colorDataVariableGridLayout );
}

void GlyphEditor::onColorDataNumberOfVariableValueChanged()
{
    updateVariableGridLayout( ui->colorDataNumberOfVariablesSpinBox, ui->colorDataVariableGridLayout );
}

void GlyphEditor::onApply()
{
    if( !m_web_sockets->isConnected() || !m_apply_id.isEmpty() ) return;

    if( !m_has_last_snap_shot )
    {
        m_last_snap_shot     = captureUiSnapshot();
        m_has_last_snap_shot = true;
        return;
    }

    const auto now = captureUiSnapshot();
    const auto diff = settingsDiff( now, &m_last_snap_shot );
    if( diff.isEmpty() ) return;

    sendApply( diff );
    for( auto it = diff.constBegin(); it != diff.constEnd(); ++it ) m_wire_settings.insert( it.key(), it.value() );
    emit glyphParameterUpdate();
    m_last_snap_shot     = now;
    m_has_last_snap_shot = true;
}

// スナップショットの差分を通信形式で返す。比較元がなければ全項目を返す。
QJsonObject GlyphEditor::settingsDiff( const GlyphUiSnapshot& now, const GlyphUiSnapshot* previous )
{
    const auto kType                 = QString::fromUtf8( Protocol::Key::Type );
    const auto kScaleFactor          = QString::fromUtf8( Protocol::Key::ScaleFactor );
    const auto kDirection1           = QString::fromUtf8( Protocol::Key::Direction1 );
    const auto kDirection2           = QString::fromUtf8( Protocol::Key::Direction2 );
    const auto kDirection3           = QString::fromUtf8( Protocol::Key::Direction3 );
    const auto kSizeMode             = QString::fromUtf8( Protocol::Key::SizeMode );
    const auto kSizeVariables        = QString::fromUtf8( Protocol::Key::SizeVariables );
    const auto kDistributionMode     = QString::fromUtf8( Protocol::Key::DistributionMode );
    const auto kNumberOfSamplePoints = QString::fromUtf8( Protocol::Key::NumberOfSamplePoints );
    const auto kSeed                 = QString::fromUtf8( Protocol::Key::Seed );
    const auto kStride               = QString::fromUtf8( Protocol::Key::Stride );
    const auto kColorMap             = QString::fromUtf8( Protocol::Key::ColorMap );
    const auto kColorDataMode        = QString::fromUtf8( Protocol::Key::ColorDataMode );
    const auto kColorDataVariables   = QString::fromUtf8( Protocol::Key::ColorDataVariables );

    QJsonObject diff;

    auto putInt = [&]( const QString& key, int v )
    {
        diff.insert( key, v );
    };
    auto putDouble = [&]( const QString& key, double v )
    {
        diff.insert( key, v );
    };
    auto putIntArray = [&]( const QString& key, const QVector<int>& vec )
    {
        QJsonArray a;
        for( int v : vec ) a.append( v );
        diff.insert( key, a );
    };

    // Type
    if( !previous || now.type != previous->type ) putInt( kType, now.type );

    // ScaleFactor
    if( !previous || !fuzzyEqual( now.scaleFactor, previous->scaleFactor ) ) putDouble( kScaleFactor, now.scaleFactor );

    // Direction
    if( !previous || now.dir1 != previous->dir1 ) putInt( kDirection1, now.dir1 );
    if( !previous || now.dir2 != previous->dir2 ) putInt( kDirection2, now.dir2 );
    if( !previous || now.dir3 != previous->dir3 ) putInt( kDirection3, now.dir3 );

    // Size
    if( !previous || now.sizeMode != previous->sizeMode ) putInt( kSizeMode, static_cast<int>( now.sizeMode ) );

    if( !previous || now.sizeVariables != previous->sizeVariables ) putIntArray( kSizeVariables, now.sizeVariables );

    // Distribution
    if( !previous || now.distributionMode != previous->distributionMode ) putInt( kDistributionMode, static_cast<int>( now.distributionMode ) );

    if( !previous || now.numberOfSamplePoints != previous->numberOfSamplePoints ) putInt( kNumberOfSamplePoints, now.numberOfSamplePoints );

    if( !previous || now.seed != previous->seed ) putInt( kSeed, now.seed );

    if( !previous || now.stride != previous->stride ) putInt( kStride, now.stride );

    // ColorMap
    if( !previous || now.colorMap != previous->colorMap )
    {
        QJsonArray a;
        for( const auto& c : now.colorMap )
        {
            a.append( c.red() );
            a.append( c.green() );
            a.append( c.blue() );
        }
        diff.insert( kColorMap, a );
    }

    // ColorData
    if( !previous || now.colorDataMode != previous->colorDataMode ) putInt( kColorDataMode, static_cast<int>( now.colorDataMode ) );

    if( !previous || now.colorDataVariables != previous->colorDataVariables ) putIntArray( kColorDataVariables, now.colorDataVariables );

    return diff;
}

// 手動操作と MCP で共通の Apply メッセージを送信する。
bool GlyphEditor::sendApply( QJsonObject diff, const QString& applyId )
{
    diff.insert( QString::fromUtf8( Protocol::Key::Event ), QString::fromUtf8( Protocol::Events::GlyphParameter ) );
    if( !applyId.isEmpty() ) diff.insert( QString::fromUtf8( Protocol::Key::ApplyId ), applyId );
    const auto message = QJsonDocument( diff ).toJson( QJsonDocument::Compact );
    const auto sent = m_web_sockets->text()->sendTextMessage( message );
    qDebug().noquote() << "[GlyphEditor::onApply] diff(pretty):\n" << QJsonDocument( diff ).toJson( QJsonDocument::Indented );
    return sent > 0;
}

namespace
{
const QStringList kDataModes{ "Constant", "Variable Array" };
const QStringList kDistributionModes{ "Uniform", "All Points", "Every Nth Point" };
}

// 適用済み設定と GUI の未適用変更の有無を MCP に返す。
QVariant GlyphEditor::appliedSettings() const
{
    if( !m_web_sockets->isConnected() || !m_has_initial_settings || !m_has_last_snap_shot ||
        m_variable_list.size() < 3 ) return {};

    const auto& s = m_last_snap_shot;
    const auto variableNames = [this]( std::string_view key )
    {
        QStringList names;
        const auto indices = m_wire_settings.value( QString::fromUtf8( key ) ).toArray();
        for( const auto& value : indices )
        {
            const int index = value.toInt( -1 );
            if( index >= 0 ) names.append( QStringLiteral( "q%1" ).arg( qint64( index ) + 1 ) );
        }
        return names;
    };
    if( ui->typeComboBox->itemText( s.type ).isEmpty() ||
        m_variable_list.value( s.dir1 ).isEmpty() ||
        m_variable_list.value( s.dir2 ).isEmpty() ||
        m_variable_list.value( s.dir3 ).isEmpty() ||
        s.dir1 == s.dir2 || s.dir1 == s.dir3 || s.dir2 == s.dir3 ) return {};

    const auto preset = ColorMapEditor::presetName( s.colorMap );
    QVariantList rgb;
    if( preset.isEmpty() )
    {
        for( const auto& color : s.colorMap )
            rgb.append( QVariant( QVariantList{ color.red(), color.green(), color.blue() } ) );
    }
    using namespace Protocol::Key;
    return QVariantMap{
        { QString::fromUtf8( McpGlyphType ), ui->typeComboBox->itemText( s.type ) },
        { QString::fromUtf8( McpGlyphScaleFactor ), s.scaleFactor },
        { QString::fromUtf8( McpGlyphDirection1 ), m_variable_list.at( s.dir1 ) },
        { QString::fromUtf8( McpGlyphDirection2 ), m_variable_list.at( s.dir2 ) },
        { QString::fromUtf8( McpGlyphDirection3 ), m_variable_list.at( s.dir3 ) },
        { QString::fromUtf8( McpGlyphSizeMode ), kDataModes.at( s.sizeMode ) },
        { QString::fromUtf8( McpGlyphSizeVariables ), variableNames( SizeVariables ) },
        { QString::fromUtf8( McpGlyphDistributionMode ), kDistributionModes.at( s.distributionMode ) },
        { QString::fromUtf8( McpGlyphNumberOfSamplePoints ), m_wire_settings.value( QString::fromUtf8( NumberOfSamplePoints ) ).toInt( s.numberOfSamplePoints ) },
        { QString::fromUtf8( McpGlyphSeed ), m_wire_settings.value( QString::fromUtf8( Seed ) ).toInt( s.seed ) },
        { QString::fromUtf8( McpGlyphStride ), m_wire_settings.value( QString::fromUtf8( Stride ) ).toInt( s.stride ) },
        { QString::fromUtf8( McpGlyphColorMap ), preset.isEmpty() ? QVariant() : QVariant( preset ) },
        { QString::fromUtf8( McpGlyphColorMapRgb ), preset.isEmpty() ? QVariant( rgb ) : QVariant() },
        { QString::fromUtf8( McpGlyphColorMode ), kDataModes.at( s.colorDataMode ) },
        { QString::fromUtf8( McpGlyphColorVariables ), variableNames( ColorDataVariables ) },
        { QString::fromUtf8( McpPlotHasUnappliedChanges ), m_apply_id.isEmpty() && hasUnappliedChanges() }
    };
}

// 設定値の差分と、数値欄の入力途中の編集を確認する。
bool GlyphEditor::hasUnappliedChanges() const
{
    return !ui->scaleFactorDoubleSpinBox->hasAcceptableInput() ||
        !ui->numberOfSamplePointsSpinBox->hasAcceptableInput() ||
        !ui->seedSpinBox->hasAcceptableInput() || !ui->strideSpinBox->hasAcceptableInput() ||
        !ui->sizeNumberOfVariablesSpinBox->hasAcceptableInput() ||
        !ui->colorDataNumberOfVariablesSpinBox->hasAcceptableInput() ||
        !settingsDiff( captureUiSnapshot(), &m_last_snap_shot ).isEmpty();
}

// 省略値を維持した候補を検証し、GUI を変更せずに通信差分またはエラーを返す。
QString GlyphEditor::prepareMCPApply( const QJsonObject& arguments, QJsonObject& diff, QString& message ) const
{
    const auto fail = [&]( const char* code, const QString& detail )
    {
        message = detail;
        return QString::fromLatin1( code );
    };
    if( !m_web_sockets->isConnected() )
        return fail( "not_connected", "Connect to PBVR Server before applying Glyph settings." );
    if( !m_is_operator )
        return fail( "permission_denied", "Glyph settings require operator permission." );
    if( !m_has_initial_settings || !m_has_last_snap_shot || m_variable_list.size() < 3 )
        return fail( "glyph_unavailable", "Glyph settings require an initialized dataset with at least three variables." );
    if( m_apply_uncertain )
        return fail( "glyph_apply_failed", "The previous server Apply state is unknown. Reconnect and initialize before applying Glyph settings." );
    if( !m_apply_id.isEmpty() || m_color_map_editing || hasUnappliedChanges() )
        return fail( "glyph_unapplied_changes", "Finish or discard the pending Glyph Editor changes before applying settings." );

    auto candidate = m_last_snap_shot;
    using namespace Protocol::Key;
    const auto kSizeVariables = QString::fromUtf8( SizeVariables );
    const auto kColorVariables = QString::fromUtf8( ColorDataVariables );
    const auto kSamplePoints = QString::fromUtf8( NumberOfSamplePoints );
    const auto kSeed = QString::fromUtf8( Seed );
    const auto kStride = QString::fromUtf8( Stride );
    const auto variableIndex = [this]( const QJsonValue& value )
    {
        return value.isString() ? static_cast<int>( m_variable_list.indexOf( value.toString() ) ) : -1;
    };
    const auto readVariables = [&]( const QJsonValue& value, QVector<int>& variables )
    {
        const auto array = value.toArray();
        if( array.isEmpty() || array.size() > m_variable_list.size() ) return false;
        variables.clear();
        for( const auto& entry : array )
        {
            const auto index = variableIndex( entry );
            if( index < 0 ) return false;
            variables.append( index );
        }
        return true;
    };
    const auto validInteger = []( int value, const QSpinBox* spin )
    {
        return value >= spin->minimum() && value <= spin->maximum();
    };

    for( auto it = arguments.constBegin(); it != arguments.constEnd(); ++it )
    {
        const auto key = it.key();
        const auto value = it.value();
        const auto text = value.toString();
        const auto invalid = [&]()
        {
            return fail( "invalid_arguments", QStringLiteral( "Invalid Glyph argument: %1." ).arg( key ) );
        };
        if( key == QString::fromUtf8( Type ) )
        {
            candidate.type = ui->typeComboBox->findText( text, Qt::MatchExactly | Qt::MatchCaseSensitive );
            if( candidate.type < 0 ) return invalid();
        }
        else if( key == QString::fromUtf8( ScaleFactor ) )
        {
            const auto scale = value.toDouble();
            const auto cents = scale * 100;
            if( !value.isDouble() || !std::isfinite( scale ) ||
                scale < ui->scaleFactorDoubleSpinBox->minimum() || scale > ui->scaleFactorDoubleSpinBox->maximum() ||
                std::abs( cents - std::round( cents ) ) > 1e-10 ) return invalid();
            candidate.scaleFactor = std::round( cents ) / 100;
        }
        else if( key == QString::fromUtf8( Direction1 ) || key == QString::fromUtf8( Direction2 ) ||
                 key == QString::fromUtf8( Direction3 ) )
        {
            const int index = variableIndex( value );
            if( index < 0 ) return invalid();
            if( key == QString::fromUtf8( Direction1 ) ) candidate.dir1 = index;
            else if( key == QString::fromUtf8( Direction2 ) ) candidate.dir2 = index;
            else candidate.dir3 = index;
        }
        else if( key == QString::fromUtf8( SizeMode ) || key == QString::fromUtf8( ColorDataMode ) )
        {
            const auto index = kDataModes.indexOf( text );
            if( index < 0 ) return invalid();
            const auto mode = static_cast<::GlyphParameter::DataMode>( index );
            if( key == QString::fromUtf8( SizeMode ) ) candidate.sizeMode = mode;
            else candidate.colorDataMode = mode;
        }
        else if( key == QString::fromUtf8( DistributionMode ) )
        {
            const auto index = kDistributionModes.indexOf( text );
            if( index < 0 ) return invalid();
            candidate.distributionMode = static_cast<::GlyphParameter::DistributionMode>( index );
        }
        else if( key == kSizeVariables || key == kColorVariables )
        {
            auto& variables = key == kSizeVariables ? candidate.sizeVariables : candidate.colorDataVariables;
            if( !readVariables( value, variables ) ) return invalid();
        }
        else if( key == kSamplePoints || key == kSeed || key == kStride )
        {
            const auto number = value.toInt( -1 );
            if( !value.isDouble() || value.toDouble() != number ) return invalid();
            if( key == kSamplePoints )
            {
                if( !validInteger( number, ui->numberOfSamplePointsSpinBox ) ) return invalid();
                candidate.numberOfSamplePoints = number;
            }
            else if( key == kSeed )
            {
                if( !validInteger( number, ui->seedSpinBox ) ) return invalid();
                candidate.seed = number;
            }
            else
            {
                if( number < 1 || !validInteger( number, ui->strideSpinBox ) ) return invalid();
                candidate.stride = number;
            }
        }
        else if( key == QString::fromUtf8( McpColorMapPreset ) )
        {
            if( text.isEmpty() ) return invalid();
            bool presetsAvailable = false;
            candidate.colorMap = ColorMapEditor::presetColors( text, &presetsAvailable );
            if( !presetsAvailable )
                return fail( "color_map_presets_unavailable", "Failed to load the color map presets." );
            if( candidate.colorMap.isEmpty() ) return invalid();
        }
        else return invalid();
    }

    if( m_variable_list.value( candidate.dir1 ).isEmpty() ||
        m_variable_list.value( candidate.dir2 ).isEmpty() ||
        m_variable_list.value( candidate.dir3 ).isEmpty() ||
        candidate.dir1 == candidate.dir2 || candidate.dir1 == candidate.dir3 || candidate.dir2 == candidate.dir3 )
        return fail( "invalid_arguments", "Glyph directions must be three distinct dataset variables." );

    const auto validVariables = [this]( const QVector<int>& indices )
    {
        if( indices.isEmpty() || indices.size() > m_variable_list.size() ) return false;
        for( int index : indices )
            if( m_variable_list.value( index ).isEmpty() ) return false;
        return true;
    };
    const auto variableArray = ::GlyphParameter::DataMode::VariableArray;
    if( candidate.sizeMode == variableArray ? !validVariables( candidate.sizeVariables ) : arguments.contains( kSizeVariables ) )
        return fail( "invalid_arguments", "Size Variable Array requires a valid SizeVariables array." );
    if( candidate.colorDataMode == variableArray ? !validVariables( candidate.colorDataVariables ) : arguments.contains( kColorVariables ) )
        return fail( "invalid_arguments", "Color Variable Array requires a valid ColorDataVariables array." );

    const bool uniform = candidate.distributionMode == ::GlyphParameter::DistributionMode::UniformDistribution;
    const bool everyNth = candidate.distributionMode == ::GlyphParameter::DistributionMode::EveryNthPoints;
    if( uniform ? ( !validInteger( candidate.numberOfSamplePoints, ui->numberOfSamplePointsSpinBox ) ||
                    !validInteger( candidate.seed, ui->seedSpinBox ) )
                : ( arguments.contains( kSamplePoints ) || arguments.contains( kSeed ) ) )
        return fail( "invalid_arguments", "NumberOfSamplePoints and Seed must be valid and are only used in Uniform mode." );
    if( everyNth ? ( candidate.stride < 1 || !validInteger( candidate.stride, ui->strideSpinBox ) )
                 : arguments.contains( kStride ) )
        return fail( "invalid_arguments", "Stride must be between 1 and 99 and is only used in Every Nth Point mode." );

    // 使用する保持値が受信時に GUI で補正されていれば、モードの切替前に拒否する。
    const auto baseline = settingsDiff( m_last_snap_shot );
    const auto preserved = [&]( const QString& key )
    {
        return arguments.contains( key ) || baseline.value( key ) == m_wire_settings.value( key );
    };
    if( ( candidate.sizeMode == variableArray && !preserved( kSizeVariables ) ) ||
        ( candidate.colorDataMode == variableArray && !preserved( kColorVariables ) ) ||
        ( uniform && ( !preserved( kSamplePoints ) || !preserved( kSeed ) ) ) ||
        ( everyNth && !preserved( kStride ) ) )
        return fail( "invalid_arguments", "Specify valid values for the active Glyph mode; the retained values do not fit the GUI." );

    diff = settingsDiff( candidate, &m_last_snap_shot );
    // GUI の補正後と同じ値が指定された場合も、実際の保持値と異なれば送信する。
    const auto effective = settingsDiff( candidate );
    for( const auto& key : { kSizeVariables, kColorVariables, kSamplePoints, kSeed, kStride } )
    {
        if( arguments.contains( key ) && effective.value( key ) != m_wire_settings.value( key ) ) diff.insert( key, effective.value( key ) );
    }
    return {};
}

// 方向をまとめて反映し、途中の重複による GUI の自動変更を抑止する。
void GlyphEditor::applyUiPayloadWithDirections( const QJsonObject& payload, bool updateModeUi )
{
    const QSignalBlocker direction1( ui->direction1ComboBox );
    const QSignalBlocker direction2( ui->direction2ComboBox );
    const QSignalBlocker direction3( ui->direction3ComboBox );
    applyUiPayload( payload );
    if( updateModeUi )
    {
        onSizeUiState();
        onColorDataUiState();
    }
}

// 読み戻した全設定が候補に一致した場合だけ Apply を送信する。
bool GlyphEditor::beginMCPApply( const QJsonObject& diff )
{
    applyUiPayloadWithDirections( diff );
    const auto actual = captureUiSnapshot();
    const auto actualSettings = settingsDiff( actual );
    auto expected = settingsDiff( m_last_snap_shot );
    for( auto it = diff.constBegin(); it != diff.constEnd(); ++it ) expected.insert( it.key(), it.value() );
    if( actualSettings == expected )
    {
        m_apply_id = QUuid::createUuid().toString( QUuid::WithoutBraces );
        m_pending_settings = actualSettings;
        m_expected_apply_settings = m_wire_settings;
        for( auto it = diff.constBegin(); it != diff.constEnd(); ++it )
            m_expected_apply_settings.insert( it.key(), it.value() );
        setEnabled( false );
        if( sendApply( diff, m_apply_id ) ) return true;
        cancelMCPApply( false );
    }
    else
    {
        applyUiPayloadWithDirections( settingsDiff( m_last_snap_shot, &actual ) );
    }
    return false;
}

// 待機を解除し、MCP が反映した一時値を適用前の GUI 設定に戻す。
void GlyphEditor::cancelMCPApply( bool uncertain )
{
    if( m_apply_id.isEmpty() ) return;
    const auto actual = captureUiSnapshot();
    if( settingsDiff( actual ) == m_pending_settings )
        applyUiPayloadWithDirections( settingsDiff( m_last_snap_shot, &actual ) );
    m_apply_id.clear();
    m_pending_settings = {};
    m_expected_apply_settings = {};
    m_apply_uncertain = uncertain;
    setEnabled( true );
}

// 初期値、通常の通知、要求 ID 付きの Apply 応答を受け取る。
void GlyphEditor::onReceiveGlyphParameter( const QJsonObject& payload, bool isInitialization )
{
    using namespace Protocol::Key;
    const auto idKey = QString::fromUtf8( ApplyId );
    if( payload.contains( idKey ) )
    {
        if( m_apply_id.isEmpty() || payload.value( idKey ).toString() != m_apply_id ) return;
        const auto status = payload.value( QString::fromUtf8( Status ) );
        if( status.isBool() && !status.toBool() )
        {
            auto message = payload.value( QString::fromUtf8( Message ) ).toString();
            cancelMCPApply( false );
            if( message.isEmpty() ) message = "The server rejected the Glyph Apply.";
            emit mcpGlyphApplyFinished( "glyph_apply_failed", message );
            return;
        }

        auto confirmed = payload.value( QString::fromUtf8( Protocol::Key::GlyphParameter ) ).toObject();
        const auto scaleKey = QString::fromUtf8( ScaleFactor );
        const auto scale = confirmed.value( scaleKey );
        const auto expectedScale = m_expected_apply_settings.value( scaleKey );
        // Server のスケール係数は float で保持される。
        if( scale.isDouble() && static_cast<float>( expectedScale.toDouble() ) == scale.toDouble() )
            confirmed[scaleKey] = expectedScale;
        const auto actual = captureUiSnapshot();
        if( !status.toBool() || confirmed != m_expected_apply_settings || settingsDiff( actual ) != m_pending_settings )
        {
            cancelMCPApply( true );
            emit mcpGlyphApplyFinished( "glyph_apply_failed", "The server did not confirm the expected Glyph settings. The server Apply state is unknown." );
            return;
        }
        m_last_snap_shot = actual;
        m_wire_settings = std::move( confirmed );
        m_apply_id.clear();
        m_pending_settings = {};
        m_expected_apply_settings = {};
        setEnabled( true );
        emit mcpGlyphApplyFinished( {}, {} );
        return;
    }

    if( isInitialization )
    {
        invalidateSettings();
        if( payload.isEmpty() || m_variable_list.size() < 3 ) return;
    }
    else if( !m_apply_id.isEmpty() )
    {
        cancelMCPApply( true );
        emit mcpGlyphApplyFinished( "glyph_apply_failed", "Glyph settings changed while waiting for Apply. The server Apply state is unknown." );
    }

    // 有効な方向の組をまとめて受信した場合も、方向の入れ替えを維持する。
    const auto before = captureUiSnapshot();
    const auto d1 = payload.value( QString::fromUtf8( Direction1 ) ).toInt( before.dir1 );
    const auto d2 = payload.value( QString::fromUtf8( Direction2 ) ).toInt( before.dir2 );
    const auto d3 = payload.value( QString::fromUtf8( Direction3 ) ).toInt( before.dir3 );
    if( !m_variable_list.value( d1 ).isEmpty() && !m_variable_list.value( d2 ).isEmpty() &&
        !m_variable_list.value( d3 ).isEmpty() && d1 != d2 && d1 != d3 && d2 != d3 )
        applyUiPayloadWithDirections( payload, false );
    else
        applyUiPayload( payload );

    m_last_snap_shot = captureUiSnapshot();
    m_has_last_snap_shot = true;
    const auto gui = settingsDiff( m_last_snap_shot );
    for( auto it = gui.constBegin(); it != gui.constEnd(); ++it )
    {
        if( payload.contains( it.key() ) ) m_wire_settings.insert( it.key(), payload.value( it.key() ) );
    }
    const auto colorKey = QString::fromUtf8( Protocol::Key::ColorMap );
    const auto colors = m_wire_settings.value( colorKey ).toArray();
    if( !colors.isEmpty() && colors.at( 0 ).isObject() )
        m_wire_settings.insert( colorKey, gui.value( colorKey ) );
    if( isInitialization )
    {
        m_has_initial_settings = m_wire_settings.size() == gui.size() &&
            !ui->typeComboBox->itemText( m_last_snap_shot.type ).isEmpty() &&
            m_wire_settings.value( QString::fromUtf8( Type ) ) == gui.value( QString::fromUtf8( Type ) ) &&
            !m_variable_list.value( d1 ).isEmpty() && !m_variable_list.value( d2 ).isEmpty() &&
            !m_variable_list.value( d3 ).isEmpty() && d1 != d2 && d1 != d3;
    }
}
