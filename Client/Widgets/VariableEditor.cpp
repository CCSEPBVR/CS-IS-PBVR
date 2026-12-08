#include "VariableEditor.h"
#include "ui_VariableEditor.h"

#include <QStringList>
#include <QVector>
#include <cmath>
#include <limits>

namespace
{
// サーバの式の読み取り（Server/FunctionParser）に合わせた語の種類。
enum class TokenKind { Number, Variable, UnaryFunction, BinaryFunction, Plus, Minus, UnaryMinus, Multiply, Divide, Power, Left, Right, Comma };

struct Token
{
    TokenKind kind;
    QString text;
};

bool isDigit( const QChar c )
{
    return c >= QLatin1Char( '0' ) && c <= QLatin1Char( '9' );
}

bool isLowerLetter( const QChar c )
{
    return c >= QLatin1Char( 'a' ) && c <= QLatin1Char( 'z' );
}

// 引数が 1 つの関数の名前かを返す。rectfunc は Variable Editor の説明にある書き方で、サーバは rect として読み取る。
bool isUnaryFunctionName( const QString& name )
{
    static const QStringList names = {
        QStringLiteral( "sqrt" ), QStringLiteral( "cbrt" ), QStringLiteral( "log" ), QStringLiteral( "log10" ), QStringLiteral( "exp" ),
        QStringLiteral( "abs" ), QStringLiteral( "floor" ), QStringLiteral( "ceil" ), QStringLiteral( "sin" ), QStringLiteral( "cos" ),
        QStringLiteral( "tan" ), QStringLiteral( "asin" ), QStringLiteral( "acos" ), QStringLiteral( "atan" ), QStringLiteral( "sinh" ),
        QStringLiteral( "cosh" ), QStringLiteral( "tanh" ), QStringLiteral( "asinh" ), QStringLiteral( "acosh" ), QStringLiteral( "atanh" ),
        QStringLiteral( "heavi" ), QStringLiteral( "rect" ), QStringLiteral( "rectfunc" ) };
    return names.contains( name );
}

// 引数が 2 つの関数の名前かを返す。
bool isBinaryFunctionName( const QString& name )
{
    static const QStringList names = { QStringLiteral( "sigmoid" ), QStringLiteral( "gauss" ), QStringLiteral( "min" ), QStringLiteral( "max" ) };
    return names.contains( name );
}

// 変数の名前（x、y、z、qN、dqNx、dqNy、dqNz。N は 1〜23 で、先頭に 0 を付けない）なら成分の番号 N を返す。
// x、y、z は 0、変数の名前でなければ -1 を返す。
int variableNumber( const QString& name )
{
    if( name == QLatin1String( "x" ) || name == QLatin1String( "y" ) || name == QLatin1String( "z" ) ) return 0;

    QString digits;
    if( name.startsWith( QLatin1String( "dq" ) ) )
    {
        if( name.size() < 4 ) return -1;
        const QChar axis = name.back();
        if( axis != QLatin1Char( 'x' ) && axis != QLatin1Char( 'y' ) && axis != QLatin1Char( 'z' ) ) return -1;
        digits = name.mid( 2, name.size() - 3 );
    }
    else if( name.startsWith( QLatin1Char( 'q' ) ) )
    {
        digits = name.mid( 1 );
    }
    else
    {
        return -1;
    }

    if( digits.isEmpty() || digits.size() > 2 || digits.front() == QLatin1Char( '0' ) ) return -1;
    for( const QChar c : digits )
    {
        if( !isDigit( c ) ) return -1;
    }
    const int number = digits.toInt();
    return number <= 23 ? number : -1;
}

// 語の並びが、サーバが正しく読み取れる式の形になっているかを調べる。
class ExpressionSyntax
{
public:
    explicit ExpressionSyntax( const QVector<Token>& tokens )
        : m_tokens( tokens )
    {
    }

    // 式全体が正しい形なら true を返す。誤りがある場合は、errorIndex() がその位置の語を指す。
    bool check()
    {
        return expression() && m_index == m_tokens.size();
    }

    qsizetype errorIndex() const
    {
        return m_index;
    }

private:
    // 次の語が kind なら読み進める。
    bool accept( const TokenKind kind )
    {
        if( m_index >= m_tokens.size() || m_tokens.at( m_index ).kind != kind ) return false;
        ++m_index;
        return true;
    }

    // 足し算と引き算の並び。符号の "-" は、ここ（式の先頭、"(" の直後）にだけ置ける。
    bool expression()
    {
        accept( TokenKind::UnaryMinus );
        if( !term() ) return false;
        while( accept( TokenKind::Plus ) || accept( TokenKind::Minus ) )
        {
            if( !term() ) return false;
        }
        return true;
    }

    // 掛け算と割り算の並び。
    bool term()
    {
        if( !power() ) return false;
        while( accept( TokenKind::Multiply ) || accept( TokenKind::Divide ) )
        {
            if( !power() ) return false;
        }
        return true;
    }

    // 累乗の並び。
    bool power()
    {
        if( !atom() ) return false;
        while( accept( TokenKind::Power ) )
        {
            if( !atom() ) return false;
        }
        return true;
    }

    // 数値、変数、関数の呼び出し、括弧で囲んだ式。
    bool atom()
    {
        if( accept( TokenKind::Number ) || accept( TokenKind::Variable ) ) return true;
        if( accept( TokenKind::UnaryFunction ) ) return accept( TokenKind::Left ) && expression() && accept( TokenKind::Right );
        if( accept( TokenKind::BinaryFunction ) )
        {
            return accept( TokenKind::Left ) && expression() && accept( TokenKind::Comma ) && expression() && accept( TokenKind::Right );
        }
        if( accept( TokenKind::Left ) ) return expression() && accept( TokenKind::Right );
        return false;
    }

    const QVector<Token>& m_tokens;
    qsizetype m_index = 0;
};
}

VariableEditor::VariableEditor(QWidget *parent)
    : QDialog( parent )
    , ui (new Ui::VariableEditor )
    , m_model( new QStandardItemModel( this ) )
    , m_type( COLOR )
    , m_transfer_function( nullptr )
{
    ui->setupUi( this );

    ui->treeView->setModel( m_model );
    ui->treeView->setEditTriggers( QAbstractItemView::DoubleClicked | QAbstractItemView::SelectedClicked );

    connect( ui->cancelPushButton, &QPushButton::clicked, this, &VariableEditor::close );
    connect( ui->OKPushButton, &QPushButton::clicked, this, &VariableEditor::accept );
}

VariableEditor::~VariableEditor()
{
    delete ui;
}

void VariableEditor::setup( TYPE type, TransferFunction* transferFunction )
{
    m_type = type;
    m_transfer_function = transferFunction;
}

void VariableEditor::initialize()
{
    if( !m_transfer_function ) return;

    m_model->clear();
    m_model->setColumnCount( 2 );
    m_model->setHorizontalHeaderLabels( QStringList() << "Name" << "Variable" );

    const std::size_t count = m_transfer_function->count();

    for( std::size_t i = 0; i < count; ++i )
    {
        QString name;
        QString variable;

        if( m_type == COLOR )
        {
            name = QString( "C%1" ).arg( i + 1 );
            variable = QString::fromUtf8( m_transfer_function->at(i).color.variable );
        }
        else if( m_type == OPACITY )
        {
            name = QString( "O%1" ).arg( i + 1 );
            variable = QString::fromUtf8( m_transfer_function->at(i).opacity.variable );
        }

        QStandardItem* nameItem = new QStandardItem( name );
        nameItem->setEditable( false ); // Name列は編集不可

        QStandardItem* variableItem = new QStandardItem( variable );
        variableItem->setEditable( true ); // Variable列は編集可能

        QList<QStandardItem*> row;
        row << nameItem << variableItem;

        m_model->appendRow( row );
    }

    ui->treeView->resizeColumnToContents( 0 );
}

// 伝達関数の変数の式が、サーバが正しく読み取れる書き方かどうかを調べる。サーバは式を検査しないので、送る前の確認に使う。
// numberOfVariables はデータの成分数（q1〜qN の N）で、0 以下なら N を 23 までとして調べる。
// 誤りがある場合は、該当する名前や語を detail に入れる（Syntax で detail が空なら、式が途中で終わっている）。
VariableEditor::ExpressionError VariableEditor::checkExpression( const QString& expression, const int numberOfVariables, QString* detail )
{
    const auto fail = [detail]( const ExpressionError error, const QString& text )
    {
        if( detail ) *detail = text;
        return error;
    };

    // サーバは最初に空白を取り除き、X、Y、Z を小文字にしてから読み取る。
    QString text = expression;
    text.remove( QLatin1Char( ' ' ) );
    if( text.isEmpty() ) return fail( ExpressionError::Empty, {} );

    // 使える文字は、数字、英小文字、X、Y、Z、演算子、括弧、カンマ、小数点だけ。
    const qsizetype size = text.size();
    const auto isAsciiWord = []( const QChar c )
    {
        return isDigit( c ) || isLowerLetter( c ) || ( c >= QLatin1Char( 'A' ) && c <= QLatin1Char( 'Z' ) );
    };
    for( qsizetype i = 0; i < size; ++i )
    {
        const QChar c = text.at( i );
        const bool isAxis = c == QLatin1Char( 'X' ) || c == QLatin1Char( 'Y' ) || c == QLatin1Char( 'Z' );
        if( isDigit( c ) || isLowerLetter( c ) || isAxis || QStringLiteral( "+-*/^(),." ).contains( c ) ) continue;

        // 使えない文字が英大文字なら、それを含む語（例 Q1、SQRT）をまとめて返す。それ以外はその文字を返す。
        qsizetype begin = i;
        qsizetype end = i + 1;
        if( isAsciiWord( c ) )
        {
            while( begin > 0 && isAsciiWord( text.at( begin - 1 ) ) ) --begin;
            while( end < size && isAsciiWord( text.at( end ) ) ) ++end;
        }
        else if( c.isHighSurrogate() && end < size && text.at( end ).isLowSurrogate() )
        {
            ++end;
        }
        return fail( ExpressionError::UnknownName, text.mid( begin, end - begin ) );
    }
    text.replace( QLatin1Char( 'X' ), QLatin1Char( 'x' ) );
    text.replace( QLatin1Char( 'Y' ), QLatin1Char( 'y' ) );
    text.replace( QLatin1Char( 'Z' ), QLatin1Char( 'z' ) );

    // サーバと同じ区切り方で語に分ける。
    QVector<Token> tokens;
    int terms = 0; // 括弧を除いた語の数
    qsizetype pos = 0;
    while( pos < size )
    {
        const QChar c = text.at( pos );
        if( isDigit( c ) )
        {
            // 数値は、整数部、小数部、指数部の順に読む（サーバが使う strtod と同じ範囲）。
            qsizetype end = pos;
            while( end < size && isDigit( text.at( end ) ) ) ++end;
            if( end < size && text.at( end ) == QLatin1Char( '.' ) )
            {
                ++end;
                while( end < size && isDigit( text.at( end ) ) ) ++end;
            }
            if( end < size && text.at( end ) == QLatin1Char( 'e' ) )
            {
                qsizetype exponent = end + 1;
                if( exponent < size && ( text.at( exponent ) == QLatin1Char( '+' ) || text.at( exponent ) == QLatin1Char( '-' ) ) ) ++exponent;
                if( exponent < size && isDigit( text.at( exponent ) ) )
                {
                    end = exponent;
                    while( end < size && isDigit( text.at( end ) ) ) ++end;
                }
            }
            const QString number = text.mid( pos, end - pos );
            // サーバは数値を単精度で持つので、単精度で表せない大きさは受け付けない（小さすぎて 0 になる数値は、サーバでも 0 として読まれる）。
            const double value = number.toDouble();
            if( !std::isfinite( value ) || std::abs( value ) > std::numeric_limits<float>::max() )
            {
                return fail( ExpressionError::InvalidNumber, number );
            }
            tokens.append( { TokenKind::Number, number } );
            ++terms;
            pos = end;
        }
        else if( isLowerLetter( c ) )
        {
            // 名前は、英小文字と数字が続く範囲をひとまとまりとして読む。
            qsizetype end = pos;
            while( end < size && ( isLowerLetter( text.at( end ) ) || isDigit( text.at( end ) ) ) ) ++end;
            const QString name = text.mid( pos, end - pos );
            if( isUnaryFunctionName( name ) )
            {
                tokens.append( { TokenKind::UnaryFunction, name } );
            }
            else if( isBinaryFunctionName( name ) )
            {
                tokens.append( { TokenKind::BinaryFunction, name } );
            }
            else
            {
                const int number = variableNumber( name );
                if( number < 0 ) return fail( ExpressionError::UnknownName, name );
                if( numberOfVariables > 0 && number > numberOfVariables ) return fail( ExpressionError::UnknownVariable, name );
                tokens.append( { TokenKind::Variable, name } );
            }
            ++terms;
            pos = end;
        }
        else
        {
            TokenKind kind = TokenKind::Comma;
            switch( c.unicode() )
            {
            case '+': kind = TokenKind::Plus; break;
            case '-':
                // サーバは、式の先頭か "(" の直後にある "-" だけを符号として読む。
                kind = ( pos == 0 || text.at( pos - 1 ) == QLatin1Char( '(' ) ) ? TokenKind::UnaryMinus : TokenKind::Minus;
                break;
            case '*': kind = TokenKind::Multiply; break;
            case '/': kind = TokenKind::Divide; break;
            case '^': kind = TokenKind::Power; break;
            case '(': kind = TokenKind::Left; break;
            case ')': kind = TokenKind::Right; break;
            case ',': kind = TokenKind::Comma; break;
            default:
                // 数値の外にある小数点（例 .5）。
                return fail( ExpressionError::Syntax, QString( c ) );
            }
            tokens.append( { kind, QString( c ) } );
            if( kind != TokenKind::Left && kind != TokenKind::Right ) ++terms;
            ++pos;
        }
    }

    // サーバの読み取りは、語が 255 個、括弧を除いた語が 127 個を超えると正しく動かない。
    if( tokens.size() > 255 || terms > 127 ) return fail( ExpressionError::TooLong, {} );

    ExpressionSyntax syntax( tokens );
    if( !syntax.check() )
    {
        const qsizetype errorIndex = syntax.errorIndex();
        return fail( ExpressionError::Syntax, errorIndex < tokens.size() ? tokens.at( errorIndex ).text : QString() );
    }

    if( detail ) detail->clear();
    return ExpressionError::NoError;
}
