#ifndef VARIABLEEDITOR_H
#define VARIABLEEDITOR_H

#include <QDialog>
#include <QStandardItemModel>

#include "../../Shared/TransferFunction.h"

namespace Ui {
class VariableEditor;
}

class VariableEditor : public QDialog
{
    Q_OBJECT

public:
    enum TYPE
    {
        COLOR   = 0,
        OPACITY = 1,
    };

    explicit VariableEditor( QWidget *parent = nullptr );
    ~VariableEditor();

    QStandardItemModel* model() const { return m_model; }
    void setup( TYPE type, TransferFunction* transferFunction );
    void initialize();

    enum class ExpressionError { NoError, Empty, UnknownName, UnknownVariable, InvalidNumber, TooLong, Syntax };

    // 伝達関数の変数の式が、サーバが正しく読み取れる書き方かどうかを調べる。サーバは式を検査しないので、送る前の確認に使う。
    // numberOfVariables はデータの成分数（q1〜qN の N）で、0 以下なら N を 23 までとして調べる。
    // 誤りがある場合は、該当する名前や語を detail に入れる（Syntax で detail が空なら、式が途中で終わっている）。
    static ExpressionError checkExpression( const QString& expression, int numberOfVariables, QString* detail = nullptr );

private:
    Ui::VariableEditor *ui;

    QStandardItemModel* m_model = nullptr;
    TYPE m_type;
    TransferFunction* m_transfer_function;
};

#endif // VARIABLEEDITOR_H
