#ifndef JSONKEYS_H
#define JSONKEYS_H
#include <string_view>
namespace Protocol
{
namespace Key
{
inline constexpr std::string_view Event                     = "Event";
inline constexpr std::string_view UserID                    = "UserID";
inline constexpr std::string_view LoggedInUserIDs           = "LoggedInUserIDs";
inline constexpr std::string_view OperatorID                = "OperatorID";
inline constexpr std::string_view IsOperator                = "IsOperator";

// Transfer Operator
inline constexpr std::string_view TargetID                  = "TargetID";

// Transfer Operator
inline constexpr std::string_view OldOperatorID             = "OldOperatorID";
inline constexpr std::string_view NewOperatorID             = "NewOperatorID";

// Volume Data File Path
inline constexpr std::string_view VolumeDataFilePath        = "VolumeDataFilePath";

// Transfer Function File Path
inline constexpr std::string_view TransferFunctionFilePath  = "TransferFunctionFilePath";
inline constexpr std::string_view CamConnectivityFilePath   = "CamConnectivityFilePath";
inline constexpr std::string_view SlacModeFilePattern       = "SlacModeFilePattern";
inline constexpr std::string_view RequestId                 = "RequestId";
inline constexpr std::string_view Status                    = "Status";
inline constexpr std::string_view Message                   = "Message";
inline constexpr std::string_view RequiredFileType          = "RequiredFileType";

// Initialize Parameter
inline constexpr std::string_view VizMode                   = "VizMode";
inline constexpr std::string_view SamplingType              = "SamplingType";
inline constexpr std::string_view TransferFunctionParameter = "TransferFunctionParameter";
inline constexpr std::string_view EnsembleTransferFunctionParameter = "EnsembleTransferFunctionParameter";
inline constexpr std::string_view GlyphParameter            = "GlyphParameter";
inline constexpr std::string_view PlotOverLineParameter     = "PlotOverLineParameter";
inline constexpr std::string_view PlotOverTimeParameter     = "PlotOverTimeParameter";

// Update IS TimeStep
inline constexpr std::string_view UpdateMaxTimeStep         = "UpdateMaxTimeStep";

// Chat
inline constexpr std::string_view Text                      = "Text";

// Share View
inline constexpr std::string_view Matrix                    = "Matrix";

// Share Point
inline constexpr std::string_view X                         = "X";
inline constexpr std::string_view Y                         = "Y";
inline constexpr std::string_view Z                         = "Z";
inline constexpr std::string_view Dx                        = "Dx";
inline constexpr std::string_view Dy                        = "Dy";
inline constexpr std::string_view Dz                        = "Dz";

// ObjectEditor
inline constexpr std::string_view Objects                   = "Objects";
inline constexpr std::string_view UUID                      = "UUID"; // FIXME:リモートファイルダイアログと重複している。
inline constexpr std::string_view Deleted                   = "Deleted";
inline constexpr std::string_view FocusUUID                 = "FocusUUID";
inline constexpr std::string_view TmpIsDisplay              = "TmpIsDisplay";
inline constexpr std::string_view IsDisplay                 = "IsDisplay";
inline constexpr std::string_view TmpIsKeepInitial          = "TmpIsKeepInitial";
inline constexpr std::string_view IsKeepInitial             = "IsKeepInitial";
inline constexpr std::string_view TmpIsKeepFinal            = "TmpIsKeepFinal";
inline constexpr std::string_view IsKeepFinal               = "IsKeepFinal";
inline constexpr std::string_view TmpIsFocus                = "TmpIsFocus";
inline constexpr std::string_view IsFocus                   = "IsFocus";
inline constexpr std::string_view TmpParticleLimit          = "TmpParticleLimit";
inline constexpr std::string_view ParticleLimit             = "ParticleLimit";
inline constexpr std::string_view IsEnsemble                = "IsEnsemble";
// inline constexpr std::string_view TmpExtraOpacityFactor     = "TmpExtraOpacityFactor";
// inline constexpr std::string_view ExtraOpacityFactor        = "ExtraOpacityFactor";
inline constexpr std::string_view TmpCoordinateX            = "TmpCoordinateX";
inline constexpr std::string_view CoordinateX               = "CoordinateX";
inline constexpr std::string_view TmpCoordinateY            = "TmpCoordinateY";
inline constexpr std::string_view CoordinateY               = "CoordinateY";
inline constexpr std::string_view TmpCoordinateZ            = "TmpCoordinateZ";
inline constexpr std::string_view CoordinateZ               = "CoordinateZ";
inline constexpr std::string_view IsExport                  = "IsExport";
inline constexpr std::string_view ExportDirectory           = "ExportDirectory";
inline constexpr std::string_view TmpPolygonColor           = "TmpPolygonColor";
inline constexpr std::string_view PolygonColor              = "PolygonColor";
inline constexpr std::string_view TmpPolygonOpacity         = "TmpPolygonOpacity";
inline constexpr std::string_view PolygonOpacity            = "PolygonOpacity";
inline constexpr std::string_view CurrentMinObjectCoord     = "CurrentMinObjectCoord";
inline constexpr std::string_view CurrentMaxObjectCoord     = "CurrentMaxObjectCoord";
inline constexpr std::string_view ResultMinObjectCoords     = "ResultMinObjectCoords";
inline constexpr std::string_view ResultMaxObjectCoords     = "ResultMaxObjectCoords";
inline constexpr std::string_view CurrentImportedTimeStep   = "CurrentImportedTimeStep";
inline constexpr std::string_view NeedSameTimeStepReplace   = "NeedSameTimeStepReplace";

// TransferFunctionEditor
inline constexpr std::string_view NumberOfTransferFunction  = "NumberOfTransferFunction";
inline constexpr std::string_view Index                     = "Index";
inline constexpr std::string_view Data                      = "Data";
inline constexpr std::string_view ColorSynthesizer          = "ColorSynthesizer";
inline constexpr std::string_view OpacitySynthesizer        = "OpacitySynthesizer";
inline constexpr std::string_view ColorFunction             = "ColorFunction";
inline constexpr std::string_view ColorVariable             = "ColorVariable";
inline constexpr std::string_view ColorRangeMode            = "ColorRangeMode";
inline constexpr std::string_view ColorUserRangeMin         = "ColorUserRangeMin";
inline constexpr std::string_view ColorUserRangeMax         = "ColorUserRangeMax";
inline constexpr std::string_view ColorServerRangeMin       = "ColorServerRangeMin";
inline constexpr std::string_view ColorServerRangeMax       = "ColorServerRangeMax";
inline constexpr std::string_view ColorMap                  = "ColorMap";
inline constexpr std::string_view R                         = "R";
inline constexpr std::string_view G                         = "G";
inline constexpr std::string_view B                         = "B";
inline constexpr std::string_view ColorHistogram            = "ColorHistogram";
inline constexpr std::string_view OpacityFunction           = "OpacityFunction";
inline constexpr std::string_view OpacityVariable           = "OpacityVariable";
inline constexpr std::string_view OpacityRangeMode          = "OpacityRangeMode";
inline constexpr std::string_view OpacityUserRangeMin       = "OpacityUserRangeMin";
inline constexpr std::string_view OpacityUserRangeMax       = "OpacityUserRangeMax";
inline constexpr std::string_view OpacityServerRangeMin     = "OpacityServerRangeMin";
inline constexpr std::string_view OpacityServerRangeMax     = "OpacityServerRangeMax";
inline constexpr std::string_view OpacityMap                = "OpacityMap";
inline constexpr std::string_view OpacityHistogram          = "OpacityHistogram";

// EnsembleTransferFunctionEditor
inline constexpr std::string_view Statistic                 = "Statistic";
inline constexpr std::string_view EnsembleVariable          = "EnsembleVariable";
inline constexpr std::string_view EnsembleUserRangeMode     = "EnsembleUserRangeMode";
inline constexpr std::string_view EnsembleUserRangeMin      = "EnsembleUserRangeMin";
inline constexpr std::string_view EnsembleUserRangeMax      = "EnsembleUserRangeMax";
inline constexpr std::string_view EnsembleServerRangeMin    = "EnsembleServerRangeMin";
inline constexpr std::string_view EnsembleServerRangeMax    = "EnsembleServerRangeMax";
inline constexpr std::string_view EnsembleColorMap          = "EnsembleColorMap";
inline constexpr std::string_view EnsembleOpacityMap        = "EnsembleOpacityMap";
inline constexpr std::string_view EnsembleHistogram         = "EnsembleHistogram";
inline constexpr std::string_view LogScaleStatistics        = "LogScaleStatistics";
inline constexpr std::string_view NumEnsemble               = "NumEnsemble";
inline constexpr std::string_view MemberOutput              = "MemberOutput";

// Repetition Level Control
inline constexpr std::string_view RepeatLevel               = "RepeatLevel";

// MCPファイル通信
inline constexpr std::string_view McpCommand                = "Command";
inline constexpr std::string_view McpArguments              = "Arguments";
inline constexpr std::string_view McpIpAddress              = "IpAddress";
inline constexpr std::string_view McpConnected              = "Connected";
inline constexpr std::string_view McpConnection             = "connection";
inline constexpr std::string_view McpConnectedState         = "connected";
inline constexpr std::string_view McpInitialized            = "initialized";
inline constexpr std::string_view McpInitializationPending  = "initialization_pending";
inline constexpr std::string_view McpHost                   = "host";
inline constexpr std::string_view McpPort                   = "port";
inline constexpr std::string_view McpInitialization         = "initialization";
inline constexpr std::string_view McpMode                   = "mode";
inline constexpr std::string_view McpSamplingType           = "sampling_type";
inline constexpr std::string_view McpVolumeDataFilePath     = "volume_data_file_path";
inline constexpr std::string_view McpTransferFunctionFilePath = "transfer_function_file_path";
inline constexpr std::string_view McpUserId                 = "user_id";
inline constexpr std::string_view McpLoggedInUserIds        = "logged_in_user_ids";
inline constexpr std::string_view McpOperatorId             = "operator_id";
inline constexpr std::string_view McpChatLog                = "ChatLog";
inline constexpr std::string_view McpShareList              = "ShareList";
inline constexpr std::string_view McpView                   = "View";
inline constexpr std::string_view McpDisconnected           = "Disconnected";
inline constexpr std::string_view McpServerPointObjectRegistered = "ServerPointObjectRegistered";
inline constexpr std::string_view McpObjectRegistered      = "ObjectRegistered";
inline constexpr std::string_view McpApplied                = "Applied";
inline constexpr std::string_view McpConnectionReason       = "Reason";
inline constexpr std::string_view McpRepetitionLevel        = "RepetitionLevel";
inline constexpr std::string_view McpAnimationControl      = "animation_control";
inline constexpr std::string_view McpAnimationCapture      = "image_capture";
inline constexpr std::string_view McpAnimationImageFileName = "image_file_name";
inline constexpr std::string_view McpAnimationInterpolation = "interpolation";
inline constexpr std::string_view McpTotalKeyFrames         = "total_key_frames";
inline constexpr std::string_view McpTotalAnimationFrames   = "total_animation_frames";
inline constexpr std::string_view McpAnimationPlaying      = "playing";
inline constexpr std::string_view McpAnimationFilePath     = "file_path";
inline constexpr std::string_view McpPointSize              = "PointSize";
inline constexpr std::string_view McpPreferenceCaption     = "Caption";
inline constexpr std::string_view McpPreferenceOrientationType = "OrientationType";
inline constexpr std::string_view McpPreferenceAxisType    = "AxisType";
inline constexpr std::string_view McpPreferenceBoxType     = "BoxType";
inline constexpr std::string_view McpPreferenceColor       = "Color";
inline constexpr std::string_view McpPreferenceShowFps     = "ShowFps";
inline constexpr std::string_view McpPreferenceShowTimeStep = "ShowTimeStep";
inline constexpr std::string_view McpColorMapBarState      = "color_map_bar";
inline constexpr std::string_view McpOrientationAxisState  = "orientation_axis";
inline constexpr std::string_view McpBackgroundColorState  = "background_color";
inline constexpr std::string_view McpLabelsState           = "labels";
inline constexpr std::string_view McpFontColorState        = "font_color";
inline constexpr std::string_view McpDisplayResult         = "display";
inline constexpr std::string_view McpCaptionResult         = "caption";
inline constexpr std::string_view McpOrientationTypeResult = "orientation_type";
inline constexpr std::string_view McpAxisTypeResult        = "axis_type";
inline constexpr std::string_view McpBoxTypeResult         = "box_type";
inline constexpr std::string_view McpColorResult           = "color";
inline constexpr std::string_view McpShowFpsResult         = "show_fps";
inline constexpr std::string_view McpShowTimeStepResult    = "show_time_step";
inline constexpr std::string_view McpShading                = "shading";
inline constexpr std::string_view McpShadingType            = "shading_type";
inline constexpr std::string_view McpShadingAmbient         = "ambient";
inline constexpr std::string_view McpShadingDiffuse         = "diffuse";
inline constexpr std::string_view McpShadingSpecular        = "specular";
inline constexpr std::string_view McpShadingShininess       = "shininess";
inline constexpr std::string_view McpTranslation            = "Translation";
inline constexpr std::string_view McpScale                  = "Scale";
inline constexpr std::string_view McpRotation               = "Rotation";
inline constexpr std::string_view McpXAxis                  = "XAxis";
inline constexpr std::string_view McpYAxis                  = "YAxis";
inline constexpr std::string_view McpZAxis                  = "ZAxis";
inline constexpr std::string_view McpButton                 = "Button";
inline constexpr std::string_view McpPlayBackControl        = "play_back_control";
inline constexpr std::string_view McpPlay                   = "play";
inline constexpr std::string_view McpReverse                = "reverse";
inline constexpr std::string_view McpKeepLast               = "keep_last";
inline constexpr std::string_view McpLoop                   = "loop";
inline constexpr std::string_view McpDataRequestPending     = "data_request_pending";
inline constexpr std::string_view McpChecked                = "Checked";
inline constexpr std::string_view McpParameter              = "Parameter";
inline constexpr std::string_view McpValue                  = "Value";
inline constexpr std::string_view McpChanged                = "Changed";
inline constexpr std::string_view McpImageData              = "ImageData";
inline constexpr std::string_view McpWidth                  = "Width";
inline constexpr std::string_view McpHeight                 = "Height";
inline constexpr std::string_view McpImageWidth             = McpWidth;
inline constexpr std::string_view McpImageHeight            = McpHeight;
inline constexpr std::string_view McpViewportWidth          = "width";
inline constexpr std::string_view McpViewportHeight         = "height";
inline constexpr std::string_view McpColorMapPresets        = "ColorMapPresets";
inline constexpr std::string_view McpColorMapPreset         = "ColorMapPreset";
inline constexpr std::string_view McpExpression             = "Expression";
inline constexpr std::string_view McpMinOpacity             = "MinOpacity";
inline constexpr std::string_view McpMaxOpacity             = "MaxOpacity";
inline constexpr std::string_view McpControlPoints          = "ControlPoints";
inline constexpr std::string_view McpColorMapSelector       = "color_map_selector";
inline constexpr std::string_view McpColorMapSelectedLabel  = "selected_label";
inline constexpr std::string_view McpColorMapSelectedIndex  = "selected_index";
inline constexpr std::string_view McpColorMapSelectorIndex  = "Index";

// GlyphEditor
inline constexpr std::string_view GlyphRefreshProtocolVersion = "GlyphRefreshProtocolVersion";
inline constexpr std::string_view McpGlyph = "glyph";
inline constexpr std::string_view McpGlyphType = "type";
inline constexpr std::string_view McpGlyphScaleFactor = "scale_factor";
inline constexpr std::string_view McpGlyphDirection1 = "direction1";
inline constexpr std::string_view McpGlyphDirection2 = "direction2";
inline constexpr std::string_view McpGlyphDirection3 = "direction3";
inline constexpr std::string_view McpGlyphSizeMode = "size_mode";
inline constexpr std::string_view McpGlyphSizeVariables = "size_variables";
inline constexpr std::string_view McpGlyphDistributionMode = "distribution_mode";
inline constexpr std::string_view McpGlyphNumberOfSamplePoints = "number_of_sample_points";
inline constexpr std::string_view McpGlyphSeed = "seed";
inline constexpr std::string_view McpGlyphStride = "stride";
inline constexpr std::string_view McpGlyphColorMap = "color_map";
inline constexpr std::string_view McpGlyphColorMapRgb = "color_map_rgb";
inline constexpr std::string_view McpGlyphColorMode = "color_mode";
inline constexpr std::string_view McpGlyphColorVariables = "color_variables";
inline constexpr std::string_view Type                      = "Type"; // FIXME:リモートファイルダイアログと重複している。
inline constexpr std::string_view ScaleFactor               = "ScaleFactor";
inline constexpr std::string_view Direction1                = "Direction1";
inline constexpr std::string_view Direction2                = "Direction2";
inline constexpr std::string_view Direction3                = "Direction3";
inline constexpr std::string_view SizeMode                  = "SizeMode";
inline constexpr std::string_view SizeVariables             = "SizeVariables";
inline constexpr std::string_view DistributionMode          = "DistributionMode";
inline constexpr std::string_view NumberOfSamplePoints      = "NumberOfSamplePoints";
inline constexpr std::string_view Seed                      = "Seed";
inline constexpr std::string_view Stride                    = "Stride";
inline constexpr std::string_view ColorDataMode             = "ColorDataMode";
inline constexpr std::string_view ColorDataVariables        = "ColorDataVariables";

// PlotOverLineEditor
inline constexpr std::string_view Enable                    = "Enable";
inline constexpr std::string_view Resolution                = "Resolution";
inline constexpr std::string_view Target                    = "Target";
inline constexpr std::string_view StartCoords               = "StartCoords";
inline constexpr std::string_view EndCoords                 = "EndCoords";
inline constexpr std::string_view ValueOnLine               = "ValueOnLine";
inline constexpr std::string_view XAxis                     = "XAxis";
inline constexpr std::string_view Mask                      = "Mask";
inline constexpr std::string_view McpPlotOverLine           = "plot_over_line";
inline constexpr std::string_view McpPlotHasUnappliedChanges = "has_unapplied_changes";
inline constexpr std::string_view McpPlotResolution         = "resolution";
inline constexpr std::string_view McpPlotStartPoint         = "start_point";
inline constexpr std::string_view McpPlotEndPoint           = "end_point";
inline constexpr std::string_view McpPlotHasResult          = "has_result";
inline constexpr std::string_view McpPlotXAxis              = "x_axis";
inline constexpr std::string_view McpPlotValueOnLine        = "value_on_line";

// PlotOverTimeEditor
// Optional CS metadata; legacy IS Samples remain supported.
inline constexpr std::string_view AppliedObservation        = "AppliedObservation";
inline constexpr std::string_view Observation               = "Observation";
inline constexpr std::string_view DatasetId                 = "DatasetId";
inline constexpr std::string_view CalculationState          = "CalculationState";
inline constexpr std::string_view SampleState               = "SampleState";
inline constexpr std::string_view Snapshot                  = "Snapshot";
inline constexpr std::string_view ApplyId                   = "ApplyId";
inline constexpr std::string_view RangeStart                = "RangeStart";
inline constexpr std::string_view RangeEnd                  = "RangeEnd";
inline constexpr std::string_view Coords                    = "Coords";
inline constexpr std::string_view ValueOnTime               = "ValueOnTime";
inline constexpr std::string_view Samples                   = "Samples";
inline constexpr std::string_view McpPlotOverTime           = "plot_over_time";
inline constexpr std::string_view McpPlotEnabled            = "enabled";
inline constexpr std::string_view McpPlotVariable           = "variable";
inline constexpr std::string_view McpPlotCoords             = "coords";
inline constexpr std::string_view McpPlotTranslation        = "translation";
inline constexpr std::string_view McpPlotTimeStepCount      = "TimeStepCount";
inline constexpr std::string_view McpPlotRequestedCount     = "requested_count";
inline constexpr std::string_view McpPlotReturnedCount      = "returned_count";
inline constexpr std::string_view McpPlotSamples            = "samples";
inline constexpr std::string_view McpPlotTimeStep           = "time_step";
inline constexpr std::string_view McpPlotValues             = "values";

inline constexpr std::string_view TimeStep                  = "TimeStep";

// RemoteFileDialog
inline constexpr std::string_view Path                      = "Path";
inline constexpr std::string_view Page                      = "Page";
inline constexpr std::string_view PerPage                   = "PerPage";
inline constexpr std::string_view Files                     = "Files";
inline constexpr std::string_view Name                      = "Name";
inline constexpr std::string_view IsParent                  = "IsParent";
inline constexpr std::string_view HasNext                   = "HasNext";

// SelectedFile
inline constexpr std::string_view File                      = "File";
inline constexpr std::string_view Extension                 = "Extension";
inline constexpr std::string_view Directory                 = "Directory";
inline constexpr std::string_view Format                    = "Format";
inline constexpr std::string_view MinObjectCoord            = "MinObjectCoord";
inline constexpr std::string_view MaxObjectCoord            = "MaxObjectCoord";
inline constexpr std::string_view MinExternalCoord          = "MinExternalCoord";
inline constexpr std::string_view MaxExternalCoord          = "MaxExternalCoord";

inline constexpr std::string_view NumberOfVector            = "NumberOfVector";
inline constexpr std::string_view NumberOfElements          = "NumberOfElements";
inline constexpr std::string_view NumberOfSubvolume         = "NumberOfSubvolume";
inline constexpr std::string_view NumberOfNodes             = "NumberOfNodes";
inline constexpr std::string_view ElementType               = "ElementType";
inline constexpr std::string_view FileType                  = "FileType";
inline constexpr std::string_view StepNumber                = "StepNumber";

inline constexpr std::string_view NextTimeStep              = "NextTimeStep";
inline constexpr std::string_view MinLimit                  = "MinLimit";
inline constexpr std::string_view MaxLimit                  = "MaxLimit";
}

namespace Events
{
inline constexpr std::string_view McpSetGlyphParameter          = "SetGlyphParameter";
inline constexpr std::string_view McpGetState                   = "GetState";
inline constexpr std::string_view McpGetPlotOverLineResult      = "GetPlotOverLineResult";
inline constexpr std::string_view McpSetPlotOverLinePoints     = "SetPlotOverLinePoints";
inline constexpr std::string_view McpGetPlotOverTimeResult      = "GetPlotOverTimeResult";
inline constexpr std::string_view McpSetPlotOverTimePoint       = "SetPlotOverTimePoint";
inline constexpr std::string_view McpGetScreenshot              = "GetScreenshot";
inline constexpr std::string_view McpListColorMapPresets        = "ListColorMapPresets";
inline constexpr std::string_view McpSetColorMapPreset          = "SetColorMapPreset";
inline constexpr std::string_view McpSetOpacityMapExpression    = "SetOpacityMapExpression";
inline constexpr std::string_view McpSetOpacityMapControlPoints = "SetOpacityMapControlPoints";
inline constexpr std::string_view McpSetTransferFunctionRange   = "SetTransferFunctionRange";
inline constexpr std::string_view McpSetTransferFunctionVariable = "SetTransferFunctionVariable";
inline constexpr std::string_view McpSetColorMapSelectorToolBar  = "SetColorMapSelectorToolBar";
inline constexpr std::string_view McpConnect                    = "Connect";
inline constexpr std::string_view McpSendChat                   = "SendChat";
inline constexpr std::string_view McpGetChatLog                 = "GetChatLog";
inline constexpr std::string_view McpAddShareView               = "AddShareView";
inline constexpr std::string_view McpGetShareList               = "GetShareList";
inline constexpr std::string_view McpApplyShareView             = "ApplyShareView";
inline constexpr std::string_view McpDisconnect                 = "Disconnect";
inline constexpr std::string_view McpSetRepetitionLevel         = "SetRepetitionLevel";
inline constexpr std::string_view McpSetAnimationImageCapture   = "SetAnimationImageCapture";
inline constexpr std::string_view McpSetAnimationInterpolation  = "SetAnimationInterpolation";
inline constexpr std::string_view McpGetAnimationKeyFrame       = "GetAnimationKeyFrame";
inline constexpr std::string_view McpDeleteAnimationKeyFrame    = "DeleteAnimationKeyFrame";
inline constexpr std::string_view McpDeleteAnimationAllKeyFrames = "DeleteAnimationAllKeyFrames";
inline constexpr std::string_view McpPlayAnimation              = "PlayAnimation";
inline constexpr std::string_view McpSaveAnimationKeyFrames     = "SaveAnimationKeyFrames";
inline constexpr std::string_view McpLoadAnimationKeyFrames     = "LoadAnimationKeyFrames";
inline constexpr std::string_view McpSetPointSize                = "SetPointSize";
inline constexpr std::string_view McpSetColorMapBar              = "SetColorMapBar";
inline constexpr std::string_view McpSetOrientationAxis          = "SetOrientationAxis";
inline constexpr std::string_view McpSetBackGroundColor          = "SetBackGroundColor";
inline constexpr std::string_view McpSetResolution               = "SetResolution";
inline constexpr std::string_view McpSetLabel                    = "SetLabel";
inline constexpr std::string_view McpSetFontColor                = "SetFontColor";
inline constexpr std::string_view McpSetShading                  = "SetShading";
inline constexpr std::string_view McpSetVolumeTransform          = "SetVolumeTransform";
inline constexpr std::string_view McpOperatePlayBackControlToolBar = "OperatePlayBackControlToolBar";
inline constexpr std::string_view McpOperateTimeStepControlToolBar = "OperateTimeStepControlToolBar";
inline constexpr std::string_view McpLoadObject                  = "LoadObject";
inline constexpr std::string_view McpDeleteObject                = "DeleteObject";
inline constexpr std::string_view McpSetDisplay                  = "SetDisplay";
inline constexpr std::string_view McpSetKeepInitial              = "SetKeepInitial";
inline constexpr std::string_view McpSetKeepFinal                = "SetKeepFinal";
inline constexpr std::string_view McpSetFocus                    = "SetFocus";
inline constexpr std::string_view McpSetObjectColor              = "SetObjectColor";
inline constexpr std::string_view McpSetObjectOpacity            = "SetObjectOpacity";
inline constexpr std::string_view McpSetObjectCoordinate         = "SetObjectCoordinate";
inline constexpr std::string_view McpSetObjectExport             = "SetObjectExport";
inline constexpr std::string_view McpSetParticleLimit            = "SetParticleLimit";
inline constexpr std::string_view Join                          = "Join";
inline constexpr std::string_view Left                          = "Left";
inline constexpr std::string_view ID                            = "ID";
inline constexpr std::string_view Operator                      = "Operator";
inline constexpr std::string_view TransferOperator              = "TransferOperator";
inline constexpr std::string_view Initialize                    = "Initialize";
inline constexpr std::string_view Chat                          = "Chat";
inline constexpr std::string_view ShareView                     = "ShareView";
inline constexpr std::string_view SharePoint                    = "SharePoint";
inline constexpr std::string_view FileList                      = "FileList";
inline constexpr std::string_view SelectedFile                  = "SelectedFile";
inline constexpr std::string_view ObjectDelete                  = "ObjectDelete";
inline constexpr std::string_view ObjectInfoParameter           = "ObjectInfoParameter";
inline constexpr std::string_view ServerSideSameTimeStepReplace = "ServerSideSameTimeStepReplace";
inline constexpr std::string_view TransferFunctionParameter     = "TransferFunctionParameter";
inline constexpr std::string_view EnsembleStatisticsParameter   = "EnsembleStatisticsParameter";
inline constexpr std::string_view RepetitionLevelParameter      = "RepetitionLevelParameter";
inline constexpr std::string_view GlyphParameter                = "GlyphParameter";
inline constexpr std::string_view PlotOverLineParameter         = "PlotOverLineParameter";
inline constexpr std::string_view PlotOverTimeParameter         = "PlotOverTimeParameter";
inline constexpr std::string_view RequestDataAt                 = "RequestDataAt";
inline constexpr std::string_view TimeStepControlParameter      = "TimeStepControlParameter";
inline constexpr std::string_view LatestTimeStep                = "LatestTimeStep";
}

namespace NetcdfStatus
{
inline constexpr std::string_view NeedsCamConnectivity = "NeedsCamConnectivity";
inline constexpr std::string_view NeedsSlacModes       = "NeedsSlacModes";
inline constexpr std::string_view ReadyVolume          = "ReadyVolume";
inline constexpr std::string_view SurfaceOnly          = "SurfaceOnly";
inline constexpr std::string_view Unsupported          = "Unsupported";
inline constexpr std::string_view Error                = "Error";
}
}
#endif // JSONKEYS_H
