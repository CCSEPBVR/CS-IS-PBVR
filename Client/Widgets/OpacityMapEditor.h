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
