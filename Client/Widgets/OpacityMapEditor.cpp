#include "OpacityMapEditor.h"
#include "ui_OpacityMapEditor.h"

#include <algorithm>
#include <cmath>

OpacityMapEditor::OpacityMapEditor(QWidget *parent)
    : QDialog(parent)
    , ui(new Ui::OpacityMapEditor)
    ,m_default_opacities( QVector<float> {0.0, 0.5, 1.0} )
{
    ui->setupUi(this);
    initialize();
}

OpacityMapEditor::~OpacityMapEditor()
{
    delete ui;
}

void OpacityMapEditor::setDefaultOpacityMap( const QVector<float>& opacities )
{
    m_default_opacities = opacities;
    ui->opacityMapPalette->setOpacities( opacities );
}

QVector<float> OpacityMapEditor::getOpacityMap()
{
    return ui->opacityMapPalette->getOpacities();
}

void OpacityMapEditor::initialize()
{
    ui->tabWidget->setCurrentIndex( 0 );
    resize( width(), minimumHeight() );

    initializeExpression();
    initializeControlPoints();

    connect( ui->resetPushButton, &QPushButton::clicked, this, &OpacityMapEditor::onReset );
    connect( ui->undoPushButton, &QPushButton::clicked, ui->opacityMapPalette, &OpacityMapPalette::undo );
    connect( ui->redoPushButton, &QPushButton::clicked,ui->opacityMapPalette, &OpacityMapPalette::redo );

    connect( ui->tabWidget, &QTabWidget::currentChanged, this, &OpacityMapEditor::onTabChanged );

    connect( ui->opacityLineEdit, &QLineEdit::textEdited, this, &OpacityMapEditor::onExpressionChanged );

    connect( ui->numberOfControlPointsSpinBox, &QSpinBox::valueChanged, this, &OpacityMapEditor::onNumberOfControlPointsChanged );
    connect( ui->controlPointsTableWidget, &QTableWidget::cellChanged, this, &OpacityMapEditor::onControlPointChanged );

    connect( ui->cancelPushButton, &QPushButton::clicked, this, &OpacityMapEditor::close );
    connect( ui->applyPushButton, &QPushButton::clicked, this, &OpacityMapEditor::accept );
}

void OpacityMapEditor::initializeExpression()
{
    ui->opacityLineEdit->setText( "x * 1" );
}

void OpacityMapEditor::initializeControlPoints()
{
    ui->controlPointsTableWidget->horizontalHeader()->setSectionResizeMode( QHeaderView::Stretch );
    ui->controlPointsTableWidget->setRowCount( ui->numberOfControlPointsSpinBox->value() );
}

void OpacityMapEditor::onReset()
{
    ui->opacityMapPalette->setOpacities( m_default_opacities );
}

void OpacityMapEditor::onTabChanged( int index )
{
    /*
     // * 0: Preset
     // * 1: Freeform Curve
     * 0: Expression
     * 1: Control Points
     */
    if( index == 0 )
    {
        onExpressionChanged();
        resize( width(), minimumHeight() );
    }
    else if( index == 1 )
    {
        onControlPointChanged();
        resize( width(), 500 );
    }
}

// Expression タブと同じ手順で式を評価し、256 点の不透明度マップを返す。
// 式が誤っている場合（Syntax）と、値を計算できない点がある場合（Undefined）は空のリストを返し、error に理由を入れる。
QVector<float> OpacityMapEditor::opacityMapFromExpression( const QString& expression, ExpressionError* error )
{
    std::string opacityFunctionExpression;

#ifdef Q_OS_WIN
    opacityFunctionExpression = expression.toLocal8Bit().constData();
#else
    opacityFunctionExpression = expression.toStdString();
#endif

    const float min_value = 0.0;
    const float max_value = 1.0;

    FuncParser::Variables variables;
    FuncParser::Variable variable_x;
    FuncParser::Function opacityFunction;

    char charx1[2] = "x";
    variable_x.tag(charx1);
    variables.push_back(variable_x);

    FuncParser::FunctionParser opacityFunctionParse( opacityFunctionExpression, opacityFunctionExpression.size() + 1 );
    FuncParser::FunctionParser::Error errorOpacity = opacityFunctionParse.express( opacityFunction, variables );

    if( errorOpacity != FuncParser::FunctionParser::ERR_NONE )
    {
        if( error ) *error = ExpressionError::Syntax;
        return {};
    }

    QVector<float> opacityMap;

    const float stride = ( max_value - min_value ) / ( 256 - 1 );
    float x = min_value;
    for ( std::size_t i = 0; i < 256; ++i, x += stride )
    {
        float opacity;

        variable_x = x;
        opacity = opacityFunction.eval();
        // sqrt や log に負の数を渡した場合や 0/0 のように、値を計算できない点がある式は受け付けない。
        if( std::isnan( opacity ) )
        {
            if( error ) *error = ExpressionError::Undefined;
            return {};
        }
        opacity = ( opacity > 1.0 ) ? 1.0 : ( opacity < 0 ) ? 0 : opacity;

        opacityMap.append( opacity );
    }

    if( error ) *error = ExpressionError::NoError;
    return opacityMap;
}

void OpacityMapEditor::onExpressionChanged()
{
    ExpressionError error = ExpressionError::NoError;
    const QVector<float> opacityMap = opacityMapFromExpression( ui->opacityLineEdit->text(), &error );

    ui->opacityLineEdit->setStyleSheet( error != ExpressionError::NoError ? "background-color: red;" : "" );

    if( error == ExpressionError::NoError )
    {
        ui->opacityMapPalette->setOpacities( opacityMap );
        ui->opacityMapPalette->update();
    }
}

void OpacityMapEditor::onNumberOfControlPointsChanged( int value )
{
    ui->controlPointsTableWidget->setRowCount( value );
    onControlPointChanged();
}

// Control Points タブと同じ手順で、制御点（x と不透明度の組）から 256 点の不透明度マップを作って返す。
// x の昇順に並べて線形補間し、最初の点より左と最後の点より右は端の点の値にして、結果を 0〜1 に丸める。制御点がない場合は全点 0 を返す。
QVector<float> OpacityMapEditor::opacityMapFromControlPoints( QVector<QPair<float, float>> controlPoints )
{
    const float max_value = 1.0f;
    const float min_value = 0.0f;

    // 256分割で線形補間による不透明度マップを生成
    QVector<float> opacityMap(256, 0.0f);

    std::sort(controlPoints.begin(), controlPoints.end(),
              [](const QPair<float, float>& a, const QPair<float, float>& b)
              {
                  return a.first < b.first;
              });

    if (controlPoints.isEmpty())
    {
        return opacityMap;
    }

    const float stride = (max_value - min_value) / (256 - 1);
    for (int i = 0; i < 256; ++i)
    {
        float x = min_value + i * stride;

        // 線形補間で値を決定
        float alpha = 0.0f;
        if (x <= controlPoints.first().first)
        {
            alpha = controlPoints.first().second;
        }
        else if (x >= controlPoints.last().first)
        {
            alpha = controlPoints.last().second;
        }
        else
        {
            for (int j = 0; j < controlPoints.size() - 1; ++j)
            {
                float x0 = controlPoints[j].first;
                float a0 = controlPoints[j].second;
                float x1 = controlPoints[j + 1].first;
                float a1 = controlPoints[j + 1].second;

                if (x >= x0 && x <= x1)
                {
                    float t = (x - x0) / (x1 - x0);
                    alpha = (1.0f - t) * a0 + t * a1;
                    break;
                }
            }
        }

        // 値のクリップ（0〜1）
        opacityMap[i] = std::clamp(alpha, 0.0f, 1.0f);
    }

    return opacityMap;
}

void OpacityMapEditor::onControlPointChanged()
{
    QVector<QPair<float, float>> controlPoints;
    bool valid_row;

    const int row_count = ui->controlPointsTableWidget->rowCount();

    for (int row = 0; row < row_count; ++row)
    {
        valid_row = true;
        float x = 0.0f;
        float alpha = 0.0f;

        for (int col = 0; col < 2; ++col)
        {
            QTableWidgetItem* item = ui->controlPointsTableWidget->item(row, col);
            if (!item)
            {
                valid_row = false;
                continue;
            }

            bool ok = false;
            float value = item->text().toFloat(&ok);

            // nan や inf は数値として読めても不透明度マップを計算できないので、数値でない入力と同じく無効な行として扱う。
            if (!ok || !std::isfinite(value))
            {
                valid_row = false;
            }

            // フォアグラウンド色を適切に更新（ダークモード対応）
            // QColor fg_color = ok ? (m_is_dark_mode ? Qt::white : Qt::black) : Qt::red;
            // item->setForeground(fg_color);

            if (col == 0) x = value;
            if (col == 1) alpha = value;
        }

        if (valid_row)
        {
            controlPoints.append({x, alpha});
        }
    }

    const QVector<float> opacityMap = opacityMapFromControlPoints( controlPoints );
    ui->opacityMapPalette->setOpacities(opacityMap);
    ui->opacityMapPalette->update();
}
