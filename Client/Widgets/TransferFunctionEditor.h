#ifndef TRANSFERFUNCTIONEDITOR_H
#define TRANSFERFUNCTIONEDITOR_H

#include <QDialog>
#include <QComboBox>
#include <QFileDialog>
#include <QVector>
#include <vector>

#include "WebSocketPair.h"

#include "ClientUtils.h"
#include "VariableEditor.h"
#include "ColorMapEditor.h"
#include "OpacityMapEditor.h"

#include "../../Shared/JsonKeys.h"
#include "../../Shared/TransferFunction.h"

namespace Ui
{
class TransferFunctionEditor;
}

class TransferFunctionEditor : public QDialog
{
    Q_OBJECT

public:
    explicit TransferFunctionEditor( WebSocketPair* websockets, QWidget *parent = nullptr );
    ~TransferFunctionEditor();
    void reset();
    void emitLegendTransferFunctionUpdate();

    enum class ColorMapPresetResult { Applied, NotApplied, Disabled, NotConnected, Unavailable, InvalidIndex, UnknownPreset };

    // 編集中の伝達関数の数を返す。
    int numberOfTransferFunctions() const;
    // 指定した伝達関数のカラーマップをプリセットに置き換えて Apply し、送信済みの設定への反映結果を返す。
    ColorMapPresetResult applyColorMapPreset( int index, const QString& presetName );

    enum class OpacityMapExpressionResult { Applied, NotApplied, Disabled, NotConnected, Unavailable, InvalidIndex, InvalidExpression, UndefinedValue };

    // 指定した伝達関数の不透明度マップを式の評価結果に置き換えて Apply し、送信済みの設定への反映結果を返す。
    // 反映結果とあわせて、送信済みの不透明度マップの最小値と最大値を minOpacity と maxOpacity に入れる。
    OpacityMapExpressionResult applyOpacityMapExpression( int index, const QString& expression, double& minOpacity, double& maxOpacity );

    enum class OpacityMapControlPointsResult { Applied, NotApplied, Disabled, NotConnected, Unavailable, InvalidIndex, InvalidPoints };

    // 指定した伝達関数の不透明度マップを、制御点（x と不透明度の組）を結んだ折れ線に置き換えて Apply し、送信済みの設定への反映結果を返す。
    // 反映結果とあわせて、送信済みの不透明度マップの最小値と最大値を minOpacity と maxOpacity に入れる。
    OpacityMapControlPointsResult applyOpacityMapControlPoints( int index, const QVector<QPair<double, double>>& points, double& minOpacity, double& maxOpacity );

    enum class RangeTarget { Color, Opacity };
    enum class RangeResult { Applied, NotApplied, Disabled, NotConnected, Unavailable, InvalidIndex, InvalidRange };

    // 送信済みの値の範囲の決め方と User Defined Min Max の値、および直近にサーバから届いた Server Side Min Max の値。
    struct RangeState
    {
        TransferFunction::RangeMode mode = TransferFunction::Unknown;
        double userMin = 0.0;
        double userMax = 0.0;
        double serverMin = 0.0;
        double serverMax = 0.0;
    };

    // 指定した伝達関数の色または不透明度について、値の範囲の決め方と最小・最大を設定して Apply し、送信済みの設定への反映結果を返す。
    // userMin と userMax は mode が UserRange の場合だけ使う。反映結果とあわせて、範囲の状態を state に入れる。
    RangeResult applyRange( int index, RangeTarget target, TransferFunction::RangeMode mode, double userMin, double userMax, RangeState& state );

    enum class VariableTarget { Color, Opacity };
    enum class VariableResult { Applied, NotApplied, Disabled, NotConnected, Unavailable, InvalidIndex, UnknownNumberOfVariables, InvalidExpression };

    // 指定した伝達関数の色または不透明度の変数（色や不透明度を決める量の式）を設定して Apply し、送信済みの設定への反映結果を返す。
    // 反映結果とあわせて、送信済みの設定の変数を sentVariable に入れる。
    VariableResult applyVariable( int index, VariableTarget target, const QString& variable, QString& sentVariable );

    // サーバから届いたデータの成分数（変数の式に書ける q1〜qN の N）を保持する。
    void onUpdateNumberOfVector( const int numberOfVector );
    // データの成分数を返す。まだ届いていない場合は 0 以下を返す。
    int numberOfVariables() const;

signals:
    void transferFunctionUpdate();
    void updateLastSentTransferFunction( TransferFunction* lastSentTransferFunction );

public slots:
    void onOperatorStateUpdate( const bool operatorState ); // true: 権限有り, false: 権限無し

    // NOTE:テキストソケット用
    void onReceiveTransferFunctionParameter( const QJsonObject& payload );
    void onReceiveRequestDataAtTransferFunctionParameter( const QJsonObject& payload );

    void onLoadParameter( const QString& filePath ); // KPI
    void onSaveParameter( const QString& filePath ); // KPI

private:
    enum class UpdateTarget { Color, Opacity, Both };

    Ui::TransferFunctionEditor *ui;

    WebSocketPair* m_web_sockets          = nullptr;

    bool m_is_operator                    = true;

    TransferFunction* m_transfer_function = nullptr;

    VariableEditor   m_variable_editor;
    ColorMapEditor   m_color_map_editor;
    OpacityMapEditor m_opacity_map_editor;

    TransferFunction m_last_sent_tf;
    bool m_has_last_sent = false;
    TransferFunction m_legend_transfer_function;
    bool m_has_legend_transfer_function = false;
    int m_number_of_variables = 0; // データの成分数。サーバから届くまでは 0

    void updateUIFromUserInput( UpdateTarget target );
    void updateUIFromServer( UpdateTarget target );

    template <class F>
    void updateSelectedColorTransferFunction( QComboBox* combo, F&& func )
    {
        if( !m_transfer_function ) return;

        const int idx = combo->currentIndex();
        const int tfCount = static_cast<int>( m_transfer_function->count() );
        if( idx < 0 || idx >= tfCount ) return;

        auto& color = m_transfer_function->at( static_cast<size_t>( idx ) ).color;
        std::forward<F>(func)( color );
    }

    template <class F>
    void updateSelectedOpacityTransferFunction( QComboBox* combo, F&& func )
    {
        if( !m_transfer_function ) return;

        const int idx = combo->currentIndex();
        const int tfCount = static_cast<int>( m_transfer_function->count() );
        if( idx < 0 || idx >= tfCount ) return;

        auto& opacity = m_transfer_function->at( static_cast<size_t>( idx ) ).opacity;
        std::forward<F>(func)( opacity );
    }

private slots:
    void onNumberOfTransferFunctionValueChanged( const int numberOfTransferFunction );
    // Color
    void onColorSynthesizerChanged( const QString &colorSynthesizer );
    void onColorComboBoxChanged();
    void onColorFunctionVariableChanged( const QString &colorFunctionVariable );
    void onColorFunctionVariableEditorClicked();
    void onColorRangeModeRadioButtonClicked();
    void onColorUserDefinedMinChanged( const double colorUserDefinedMin );
    void onColorUserDefinedMaxChanged( const double colorUserDefinedMax );
    void onColorMapEditorClicked();

    // Opacity
    void onOpacitySynthesizerChanged( const QString &opacitySynthesizer );
    void onOpacityComboBoxChanged();
    void onOpacityFunctionVariableChanged( const QString &opacityFunctionVariable );
    void onOpacityRangeModeRadioButtonClicked();
    void onOpacityFunctionVariableEditorClicked();
    void onOpacityUserDefinedMinChanged( const double opacityUserDefinedMin );
    void onOpacityUserDefinedMaxChanged( const double opacityUserDefinedMax );
    void onOpacityMapEditorClicked();

    void onExport();
    void onImport();
    void onApply();
};

#endif // TRANSFERFUNCTIONEDITOR_H
