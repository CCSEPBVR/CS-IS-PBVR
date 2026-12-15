#ifndef OPACITYMAPEDITOR_H
#define OPACITYMAPEDITOR_H

#include <QDialog>

#include "Function.h"
#include "FunctionParser.h"
#include "ColorMap.h"

namespace Ui {
class OpacityMapEditor;
}

class OpacityMapEditor : public QDialog
{
    Q_OBJECT

public:
    explicit OpacityMapEditor(QWidget *parent = nullptr);
    ~OpacityMapEditor();
    void setDefaultOpacityMap( const QVector<float>& colors );
    QVector<float> getOpacityMap();

    enum class ExpressionError { NoError, Syntax, Undefined };

    // Expression タブと同じ手順で式を評価し、256 点の不透明度マップを返す。
    // 式が誤っている場合（Syntax）と、値を計算できない点がある場合（Undefined）は空のリストを返し、error に理由を入れる。
    static QVector<float> opacityMapFromExpression( const QString& expression, ExpressionError* error = nullptr );

    // Control Points タブと同じ手順で、制御点（x と不透明度の組）から 256 点の不透明度マップを作って返す。
    // x の昇順に並べて線形補間し、最初の点より左と最後の点より右は端の点の値にして、結果を 0〜1 に丸める。制御点がない場合は全点 0 を返す。
    static QVector<float> opacityMapFromControlPoints( QVector<QPair<float, float>> controlPoints );

private:
    Ui::OpacityMapEditor *ui;
    void initialize();
    void initializeExpression();
    void initializeControlPoints();

private:
    QVector<float> m_default_opacities;

private slots:
    void onReset();
    void onTabChanged( int index );
    void onExpressionChanged();
    void onNumberOfControlPointsChanged( int value );
    void onControlPointChanged();
};

#endif // OPACITYMAPEDITOR_H
