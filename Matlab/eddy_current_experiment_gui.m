function fig = eddy_current_experiment_gui(varargin)
%EDDY_CURRENT_EXPERIMENT_GUI Experiment 1 serial monitor and analysis GUI.
%
% Run this function from the Matlab folder (or add the folder to the MATLAB
% path). The GUI uses serialport and programmatic UI components only; App
% Designer is not required.

if nargin == 1 && strcmpi(string(varargin{1}), "selftest")
    runEmbeddedProtocolSelfTest();
    fig = [];
    return;
elseif nargin ~= 0
    error('exp1:InvalidGuiArgument', ...
        'Use eddy_current_experiment_gui or eddy_current_experiment_gui("selftest").');
end

fig = uifigure('Name', '电磁阻尼实验', ...
    'Position', [70 50 1500 900]);
fig.CloseRequestFcn = @(~,~)onClose(fig);
root = uigridlayout(fig, [2 2]);
root.RowHeight = {52, '1x'};
root.ColumnWidth = {380, '1x'};
root.Padding = [8 8 8 8];

top = uigridlayout(root, [1 4]);
top.Layout.Row = 1;
top.Layout.Column = [1 2];
top.ColumnWidth = {210, 210, '1x', 330};
exp1Button = uibutton(top, 'Text', '实验一：电磁阻尼运动实验', ...
    'FontWeight', 'bold', 'ButtonPushedFcn', @(~,~)switchExperiment(fig, 1));
exp2Button = uibutton(top, 'Text', '实验二：暂未实现', ...
    'ButtonPushedFcn', @(~,~)switchExperiment(fig, 2));
uilabel(top, 'Text', '六路 49E 霍尔 / STM32H723 / MATLAB', ...
    'HorizontalAlignment', 'center', 'FontSize', 17, 'FontWeight', 'bold');
assumptionLabel = uilabel(top, ...
    'Text', '线性阻尼模型补齐释放段：v(0)=0，a(0)=g', ...
    'FontColor', [0.72 0.25 0.05], 'HorizontalAlignment', 'right');

controlsPanel = uipanel(root, 'Title', '控制与参数', 'Scrollable', 'on');
controlsPanel.Layout.Row = 2;
controlsPanel.Layout.Column = 1;
controls = uigridlayout(controlsPanel, [24 2]);
controls.ColumnWidth = {125, '1x'};
controls.RowHeight = [repmat({28}, 1, 17), {150}, repmat({28}, 1, 6)];
controls.RowSpacing = 5;

uilabel(controls, 'Text', '串口');
portDropdown = uidropdown(controls, 'Items', {'<无可用串口>'});
uilabel(controls, 'Text', '波特率');
baudDropdown = uidropdown(controls, ...
    'Items', {'1500000', '1000000', '921600', '2000000'}, ...
    'Value', '1500000');

uibutton(controls, 'Text', '刷新串口', ...
    'ButtonPushedFcn', @(~,~)refreshPorts(fig));
connectButton = uibutton(controls, 'Text', '连接', ...
    'ButtonPushedFcn', @(~,~)toggleConnection(fig));

uilabel(controls, 'Text', '传感器模式');
modeDropdown = uidropdown(controls, ...
    'Items', {'三对模式', '六独立模式'}, 'Value', '三对模式');
uilabel(controls, 'Text', '磁体质量 (kg)');
massField = uieditfield(controls, 'numeric', 'Value', 0.050, ...
    'Limits', [eps Inf], 'LowerLimitInclusive', 'on');
uilabel(controls, 'Text', '触发 sigma');
sigmaField = uieditfield(controls, 'numeric', 'Value', 6.0, ...
    'Limits', [0.1 100]);
uilabel(controls, 'Text', '最小阈值 (count)');
minimumDeltaField = uieditfield(controls, 'numeric', 'Value', 1000, ...
    'Limits', [1 65535], 'RoundFractionalValues', 'on');
uilabel(controls, 'Text', '迟滞 (count)');
hysteresisField = uieditfield(controls, 'numeric', 'Value', 32, ...
    'Limits', [0 65535], 'RoundFractionalValues', 'on');
uilabel(controls, 'Text', '原始流');
rawStreamCheck = uicheckbox(controls, 'Text', '启用', 'Value', true);
uilabel(controls, 'Text', '原始流降采样');
decimationField = uieditfield(controls, 'numeric', 'Value', 1, ...
    'Limits', [1 65535], 'RoundFractionalValues', 'on');
uilabel(controls, 'Text', '滚动窗口 (s)');
windowField = uieditfield(controls, 'numeric', 'Value', 5, ...
    'Limits', [0.1 120]);

uibutton(controls, 'Text', '基线校准', ...
    'ButtonPushedFcn', @(~,~)sendConfiguredCommand(fig, hex2dec('80')));
uibutton(controls, 'Text', '实验就绪', ...
    'ButtonPushedFcn', @(~,~)sendConfiguredCommand(fig, hex2dec('81')));
uibutton(controls, 'Text', '开始实验', ...
    'BackgroundColor', [0.72 0.93 0.75], ...
    'ButtonPushedFcn', @(~,~)startExperiment(fig));
uibutton(controls, 'Text', '停止实验', ...
    'BackgroundColor', [0.96 0.79 0.75], ...
    'ButtonPushedFcn', @(~,~)sendCommand(fig, hex2dec('83'), uint8.empty(1,0)));
uibutton(controls, 'Text', '清空曲线', ...
    'ButtonPushedFcn', @(~,~)clearData(fig));
uibutton(controls, 'Text', '请求状态', ...
    'ButtonPushedFcn', @(~,~)sendCommand(fig, hex2dec('86'), uint8.empty(1,0)));
uibutton(controls, 'Text', '保存 CSV', ...
    'ButtonPushedFcn', @(~,~)saveCsv(fig));
uibutton(controls, 'Text', '保存 MAT', ...
    'ButtonPushedFcn', @(~,~)saveMat(fig));

firstStationDistanceLabel = uilabel(controls, 'Text', '管顶到首站 (m)');
firstStationDistanceField = uieditfield(controls, 'numeric', ...
    'Value', 0.080, 'Limits', [0.001 0.499]);
firstStationDistanceLabel.Layout.Row = 16;
firstStationDistanceLabel.Layout.Column = 1;
firstStationDistanceField.Layout.Row = 16;
firstStationDistanceField.Layout.Column = 2;

sensorTitle = uilabel(controls, 'Text', '六路位置与极性', 'FontWeight', 'bold');
sensorTitle.Layout.Row = 17;
sensorTitle.Layout.Column = [1 2];
sensorData = table((1:6).', [0;0;0.20;0.20;0.40;0.40], ones(6,1), ...
    'VariableNames', {'Sensor', 'Position_m', 'Polarity'});
sensorTable = uitable(controls, 'Data', sensorData, ...
    'ColumnEditable', [false true true], ...
    'ColumnWidth', {60 105 75});
sensorTable.Layout.Row = 18;
sensorTable.Layout.Column = [1 2];

stateLabelTitle = uilabel(controls, 'Text', '实验状态');
stateLabel = uilabel(controls, 'Text', '未连接', 'FontWeight', 'bold');
stateLabelTitle.Layout.Row = 19; stateLabelTitle.Layout.Column = 1;
stateLabel.Layout.Row = 19; stateLabel.Layout.Column = 2;
lossTitle = uilabel(controls, 'Text', '数据包丢失');
lossLabel = uilabel(controls, 'Text', '0');
lossTitle.Layout.Row = 20; lossTitle.Layout.Column = 1;
lossLabel.Layout.Row = 20; lossLabel.Layout.Column = 2;
crcTitle = uilabel(controls, 'Text', 'CRC 错误');
crcLabel = uilabel(controls, 'Text', '0');
crcTitle.Layout.Row = 21; crcTitle.Layout.Column = 1;
crcLabel.Layout.Row = 21; crcLabel.Layout.Column = 2;
firmwareTitle = uilabel(controls, 'Text', 'DMA/UART 溢出');
firmwareLabel = uilabel(controls, 'Text', '0 / 0');
firmwareTitle.Layout.Row = 22; firmwareTitle.Layout.Column = 1;
firmwareLabel.Layout.Row = 22; firmwareLabel.Layout.Column = 2;
messageTitle = uilabel(controls, 'Text', '最近消息');
messageLabel = uilabel(controls, 'Text', '等待连接', 'FontColor', [0.2 0.2 0.2]);
messageTitle.Layout.Row = 23; messageTitle.Layout.Column = 1;
messageLabel.Layout.Row = 23; messageLabel.Layout.Column = 2;

plotsPanel = uipanel(root, 'Title', '实验一数据');
plotsPanel.Layout.Row = 2;
plotsPanel.Layout.Column = 2;
plotGrid = uigridlayout(plotsPanel, [3 3]);
plotGrid.RowHeight = {'1x', '1x', '1x'};
plotGrid.ColumnWidth = {'1x', '1x', '1x'};
axesHandles = gobjects(9, 1);
axisTitles = {'六路原始 ADC—时间', '基线修正霍尔信号', '位移—时间', ...
              '速度—时间', '加速度—时间', '电磁阻力—时间', ...
              '电磁功率—时间', '电磁耗散能量—时间', '机械能—时间'};
yLabels = {'ADC count', 'Corrected count', 'm', 'm/s', 'm/s^2', ...
           'N (estimated)', 'W (estimated)', 'J', 'J'};
for index = 1:9
    axesHandles(index) = uiaxes(plotGrid);
    title(axesHandles(index), axisTitles{index});
    xlabel(axesHandles(index), 'Time (s)');
    ylabel(axesHandles(index), yLabels{index});
    grid(axesHandles(index), 'on');
end

rawLines = gobjects(6, 1);
correctedLines = gobjects(6, 1);
colors = lines(6);
hold(axesHandles(1), 'on');
hold(axesHandles(2), 'on');
for channel = 1:6
    rawLines(channel) = plot(axesHandles(1), nan, nan, ...
        'Color', colors(channel,:), 'DisplayName', sprintf('Hall %d', channel));
    correctedLines(channel) = plot(axesHandles(2), nan, nan, ...
        'Color', colors(channel,:), 'DisplayName', sprintf('Hall %d', channel));
end
legend(axesHandles(1), 'Location', 'best');
legend(axesHandles(2), 'Location', 'best');

app.serial = [];
app.pollTimer = [];
app.parser = protocolParser("init");
app.txSequence = uint32(0);
app.baseline = zeros(1, 6);
app.threshold = zeros(1, 6);
app.lastRender = tic;
app.data = emptyData();
app.motion = emptyMotion();
app.motionDirty = true;
app.resultRecoveryPending = false;
app.resultRecoveryRequested = false;
app.firmware.processedFrames = uint32(0);
app.firmware.dmaOverruns = uint32(0);
app.firmware.txOverflows = uint32(0);
app.firmware.state = 0;
app.firmware.baselineValid = false;
app.ui.portDropdown = portDropdown;
app.ui.baudDropdown = baudDropdown;
app.ui.connectButton = connectButton;
app.ui.modeDropdown = modeDropdown;
app.ui.massField = massField;
app.ui.sigmaField = sigmaField;
app.ui.minimumDeltaField = minimumDeltaField;
app.ui.hysteresisField = hysteresisField;
app.ui.rawStreamCheck = rawStreamCheck;
app.ui.decimationField = decimationField;
app.ui.windowField = windowField;
app.ui.firstStationDistanceField = firstStationDistanceField;
app.ui.sensorTable = sensorTable;
app.ui.stateLabel = stateLabel;
app.ui.lossLabel = lossLabel;
app.ui.crcLabel = crcLabel;
app.ui.firmwareLabel = firmwareLabel;
app.ui.messageLabel = messageLabel;
app.ui.assumptionLabel = assumptionLabel;
app.ui.axes = axesHandles;
app.ui.rawLines = rawLines;
app.ui.correctedLines = correctedLines;
app.ui.exp1Button = exp1Button;
app.ui.exp2Button = exp2Button;
setappdata(fig, 'Exp1App', app);
refreshPorts(fig);
end

function data = emptyData
data.rawTime_s = zeros(0, 1);
data.rawAdc = zeros(0, 6);
data.corrected = zeros(0, 6);
data.sensorEvents = struct.empty(0, 1);
data.errors = struct.empty(0, 1);
end

function motion = emptyMotion
motion.stationCount = 0;
motion.velocityCount = 0;
motion.accelerationCount = 0;
motion.assumptionFlags = 0;
motion.position_m = nan(1, 6);
motion.eventTime_s = nan(1, 6);
motion.displacement_m = nan(1, 6);
motion.measuredTubePosition_m = nan(1, 6);
motion.eventValid = false(1, 6);
motion.eventReason = zeros(1, 6, 'uint8');
motion.velocityTime_s = nan(1, 5);
motion.velocity_mps = nan(1, 5);
motion.accelerationTime_s = nan(1, 4);
motion.acceleration_mps2 = nan(1, 4);
motion.force_N = nan(1, 4);
motion.power_W = nan(1, 4);
motion.dissipatedPower_J = nan(1, 4);
motion.dissipatedBalance_J = nan(1, 4);
motion.mechanicalTime_s = nan(1, 5);
motion.mechanicalEnergy_J = nan(1, 5);
motion.releaseReferencedMechanicalEnergy_J = nan(1, 5);
motion.releaseReferencedDissipatedEnergy_J = nan(1, 5);
motion.modelValid = false;
motion.modelTime_s = zeros(0, 1);
motion.modelDisplacement_m = zeros(0, 1);
motion.modelVelocity_mps = zeros(0, 1);
motion.modelAcceleration_mps2 = zeros(0, 1);
motion.modelForce_N = zeros(0, 1);
motion.modelPower_W = zeros(0, 1);
motion.modelDissipatedPower_J = zeros(0, 1);
motion.modelDissipatedBalance_J = zeros(0, 1);
motion.modelMechanicalEnergy_J = zeros(0, 1);
motion.modelDescription = '';
motion.modelTerminalVelocity_mps = nan;
motion.modelTimeConstant_s = nan;
motion.modelReleaseTime_s = nan;
motion.modelStationResidual_m = nan(1, 6);
motion.modelFitRmse_m = nan;
end

function switchExperiment(fig, experiment)
app = getappdata(fig, 'Exp1App');
if experiment == 2
    app.ui.messageLabel.Text = '实验二功能预留，当前版本仅实现实验一。';
    app.ui.stateLabel.Text = '实验二暂未实现';
else
    app.ui.messageLabel.Text = '当前显示实验一';
    app.ui.stateLabel.Text = '实验一';
end
end

function refreshPorts(fig)
app = getappdata(fig, 'Exp1App');
ports = string(serialportlist("available"));
if isempty(ports)
    app.ui.portDropdown.Items = {'<无可用串口>'};
    app.ui.portDropdown.Value = '<无可用串口>';
else
    lowerPorts = lower(ports);
    isUsb = contains(lowerPorts, "usbserial") ...
        | contains(lowerPorts, "usbmodem") ...
        | contains(lowerPorts, "wchusbserial") ...
        | contains(lowerPorts, "slab_usbtoUART");
    isCallout = startsWith(lowerPorts, "/dev/cu.");
    preferred = find(isUsb & isCallout);
    secondary = find(isUsb & ~isCallout);
    remaining = find(~isUsb);
    orderedPorts = ports([preferred, secondary, remaining]);
    app.ui.portDropdown.Items = cellstr(orderedPorts);
    app.ui.portDropdown.Value = char(orderedPorts(1));
end
setappdata(fig, 'Exp1App', app);
end

function toggleConnection(fig)
app = getappdata(fig, 'Exp1App');
if ~isempty(app.serial)
    stopPollTimer(app.pollTimer);
    app.pollTimer = [];
    delete(app.serial);
    app.serial = [];
    app.ui.connectButton.Text = '连接';
    app.ui.stateLabel.Text = '未连接';
    app.ui.messageLabel.Text = '串口已断开';
    setappdata(fig, 'Exp1App', app);
    return;
end

port = string(app.ui.portDropdown.Value);
if startsWith(port, "<")
    uialert(fig, '没有可用串口。请连接 USB-UART 后刷新。', '串口');
    return;
end
lowerPort = lower(port);
if contains(lowerPort, "debug-console") || contains(lowerPort, "bluetooth")
    uialert(fig, sprintf('“%s”不是实验用 USB-UART，请选择 /dev/cu.usbserial-*。', port), ...
        '串口选择错误');
    return;
end
baud = str2double(app.ui.baudDropdown.Value);
try
    app.serial = serialport(port, baud, 'Timeout', 1);
    flush(app.serial);
    % Poll in bounded batches. A minimum-packet byte callback can run close
    % to 1000 times/s during RAW_BLOCK streaming and starve UI callbacks.
    app.pollTimer = timer('ExecutionMode', 'fixedSpacing', ...
        'Period', 0.05, 'BusyMode', 'drop', ...
        'TimerFcn', @(~,~)onSerialData(fig));
    app.parser = protocolParser("init");
    app.resultRecoveryPending = false;
    app.resultRecoveryRequested = false;
    app.ui.connectButton.Text = '断开';
    app.ui.stateLabel.Text = '已连接，等待状态';
    app.ui.messageLabel.Text = sprintf('%s @ %d baud', port, baud);
    setappdata(fig, 'Exp1App', app);
    start(app.pollTimer);
    sendCommand(fig, hex2dec('86'), uint8.empty(1,0));
catch errorInfo
    stopPollTimer(app.pollTimer);
    if ~isempty(app.serial)
        try
            delete(app.serial);
        catch
        end
    end
    app.serial = [];
    app.pollTimer = [];
    setappdata(fig, 'Exp1App', app);
    uialert(fig, errorInfo.message, '串口连接失败');
end
end

function onSerialData(fig)
if ~isvalid(fig)
    return;
end
app = getappdata(fig, 'Exp1App');
if isempty(app) || isempty(app.serial) || ~isvalid(app.serial) ...
        || app.serial.NumBytesAvailable == 0
    return;
end
try
    bytes = read(app.serial, app.serial.NumBytesAvailable, "uint8");
    [app.parser, packets] = protocolParser("feed", app.parser, bytes);
    app = handlePackets(app, packets);
    app = sendAutomaticResultRequest(app);
    app.ui.lossLabel.Text = string(app.parser.packetLoss);
    app.ui.crcLabel.Text = string(app.parser.crcErrors);
    app.ui.firmwareLabel.Text = sprintf('%u / %u', ...
        app.firmware.dmaOverruns, app.firmware.txOverflows);
    if toc(app.lastRender) >= 0.05
        app = renderPlots(app);
        app.lastRender = tic;
    end
    setappdata(fig, 'Exp1App', app);
catch errorInfo
    app.ui.messageLabel.Text = ['接收错误（已继续）: ' errorInfo.message];
    setappdata(fig, 'Exp1App', app);
end
end

function app = handlePackets(app, packets)
isRaw = cellfun(@(packet) packet.type == 2 && ...
    numel(packet.payload) == 76, packets);
rawCount = nnz(isRaw);
rawTimes = zeros(6 * rawCount, 1);
rawFrames = zeros(6 * rawCount, 6);
rawIndex = 0;

for index = 1:numel(packets)
    packet = packets{index};
    if isRaw(index)
        firstSample = double(readU32(packet.payload, 1));
        values = zeros(36, 1);
        for valueIndex = 1:36
            values(valueIndex) = double(readU16(packet.payload, ...
                5 + 2*(valueIndex-1)));
        end
        rows = rawIndex + (1:6);
        rawTimes(rows) = (firstSample + (0:5)).' / 6000.0;
        rawFrames(rows, :) = reshape(values, 6, 6).';
        rawIndex = rawIndex + 6;
    else
        app = handlePacket(app, packet);
    end
end

if rawIndex == 0
    return;
end
rawTimes = rawTimes(1:rawIndex);
rawFrames = rawFrames(1:rawIndex, :);

% A new calibration resets the firmware sample index to zero. Discard the
% previous acquisition epoch so rolling-window comparisons remain ordered.
if ~isempty(app.data.rawTime_s) && rawTimes(1) <= app.data.rawTime_s(end)
    app.data.rawTime_s = zeros(0, 1);
    app.data.rawAdc = zeros(0, 6);
    app.data.corrected = zeros(0, 6);
end
polarity = double(app.ui.sensorTable.Data.Polarity).';
corrected = bsxfun(@times, bsxfun(@minus, rawFrames, app.baseline), polarity);
app.data.rawTime_s = [app.data.rawTime_s; rawTimes];
app.data.rawAdc = [app.data.rawAdc; rawFrames];
app.data.corrected = [app.data.corrected; corrected];

% Keep at least 30 seconds for export, or the requested rolling window up
% to its UI maximum. Trim in 10% chunks to avoid copying large arrays on
% every poll.
retentionSeconds = max(30, min(120, app.ui.windowField.Value));
maxRows = ceil(6000 * retentionSeconds);
if numel(app.data.rawTime_s) > ceil(1.1 * maxRows)
    keep = (numel(app.data.rawTime_s) - maxRows + 1):numel(app.data.rawTime_s);
    app.data.rawTime_s = app.data.rawTime_s(keep);
    app.data.rawAdc = app.data.rawAdc(keep, :);
    app.data.corrected = app.data.corrected(keep, :);
end
end

function app = handlePacket(app, packet)
payload = packet.payload;
switch double(packet.type)
    case 1 % STATUS
        if numel(payload) ~= 24, return; end
        state = double(payload(1));
        app.firmware.state = state;
        app.firmware.baselineValid = payload(2) ~= 0;
        app.firmware.processedFrames = readU32(payload, 5);
        app.firmware.dmaOverruns = readU32(payload, 9);
        app.firmware.txOverflows = readU32(payload, 13);
        app.ui.stateLabel.Text = stateName(state);
        if state == 5 && app.motion.stationCount == 0
            if ~app.resultRecoveryRequested
                app.resultRecoveryPending = true;
                app.ui.messageLabel.Text = sprintf( ...
                    '实验完成；正在自动补取运动结果（已处理 %u 帧）', ...
                    app.firmware.processedFrames);
            else
                app.ui.messageLabel.Text = sprintf( ...
                    '实验完成但结果仍未收到；可点“请求状态”重试（已处理 %u 帧）', ...
                    app.firmware.processedFrames);
            end
        else
            app.ui.messageLabel.Text = sprintf('状态包：已处理 %u 帧', ...
                app.firmware.processedFrames);
        end

    case 2 % RAW_BLOCK
        if numel(payload) ~= 76, return; end
        firstSample = double(readU32(payload, 1));
        values = zeros(36, 1);
        for index = 1:36
            values(index) = double(readU16(payload, 5 + 2*(index-1)));
        end
        frames = reshape(values, 6, 6).';
        times = (firstSample + (0:5)).' / 6000.0;
        polarity = double(app.ui.sensorTable.Data.Polarity).';
        corrected = bsxfun(@times, bsxfun(@minus, frames, app.baseline), polarity);
        app.data.rawTime_s = [app.data.rawTime_s; times];
        app.data.rawAdc = [app.data.rawAdc; frames];
        app.data.corrected = [app.data.corrected; corrected];

    case 3 % SENSOR_EVENT
        if numel(payload) ~= 32, return; end
        event.station = payload(1);
        event.sensorA = payload(2);
        event.sensorB = payload(3);
        event.valid = payload(4) ~= 0;
        event.reason = payload(5);
        event.peakSample = readU32(payload, 9);
        event.fraction = readF32(payload, 13);
        event.time_s = readF32(payload, 17);
        event.position_m = readF32(payload, 21);
        event.peak = readF32(payload, 25);
        event.threshold = readF32(payload, 29);
        app.data.sensorEvents(end+1, 1) = event;
        app.ui.messageLabel.Text = sprintf('传感器事件：站 %d，valid=%d', ...
            double(event.station)+1, event.valid);

    case 4 % MOTION_RESULT
        if numel(payload) ~= 264, return; end
        app.motion.stationCount = double(payload(1));
        app.motion.velocityCount = double(payload(2));
        app.motion.accelerationCount = double(payload(3));
        app.motion.assumptionFlags = double(payload(4));
        app.motion.position_m = readF32Vector(payload, 5, 6);
        app.motion.eventTime_s = readF32Vector(payload, 29, 6);
        app.motion.displacement_m = readF32Vector(payload, 53, 6);
        app.motion.eventValid = logical(payload(77:82));
        app.motion.eventReason = payload(83:88);
        app.motion.velocityTime_s = readF32Vector(payload, 89, 5);
        app.motion.velocity_mps = readF32Vector(payload, 109, 5);
        app.motion.accelerationTime_s = readF32Vector(payload, 129, 4);
        app.motion.acceleration_mps2 = readF32Vector(payload, 145, 4);
        app.motion.force_N = readF32Vector(payload, 161, 4);
        app.motion.power_W = readF32Vector(payload, 177, 4);
        app.motion.dissipatedPower_J = readF32Vector(payload, 193, 4);
        app.motion.dissipatedBalance_J = readF32Vector(payload, 209, 4);
        app.motion.mechanicalTime_s = readF32Vector(payload, 225, 5);
        app.motion.mechanicalEnergy_J = readF32Vector(payload, 245, 5);
        app.motion = buildContinuousTrajectory(app.motion, ...
            double(app.ui.massField.Value), 9.80665, 0.5, ...
            double(app.ui.firstStationDistanceField.Value));
        app.resultRecoveryPending = false;
        app.motionDirty = true;
        if app.motion.modelValid
            app.ui.messageLabel.Text = sprintf( ...
                '运动结果已接收：v_T=%.3f m/s，站位拟合 RMSE=%.1f mm', ...
                app.motion.modelTerminalVelocity_mps, ...
                1000 * app.motion.modelFitRmse_m);
        else
            app.ui.messageLabel.Text = '运动结果已接收，但连续模型参数无效';
        end
        if app.motion.stationCount == 3
            app.ui.assumptionLabel.Text = ...
                '三站时刻拟合线性阻尼：释放时 v=0、a=g，随后渐近终端速度';
        end

    case 5 % CALIBRATION_RESULT
        if numel(payload) ~= 100, return; end
        app.baseline = readF32Vector(payload, 5, 6);
        app.threshold = readF32Vector(payload, 77, 6);
        app.firmware.baselineValid = true;
        app.resultRecoveryPending = false;
        app.resultRecoveryRequested = false;
        if ~isempty(app.data.rawAdc)
            polarity = double(app.ui.sensorTable.Data.Polarity).';
            app.data.corrected = bsxfun(@times, ...
                bsxfun(@minus, app.data.rawAdc, app.baseline), polarity);
        end
        app.ui.messageLabel.Text = sprintf('基线校准完成，共 %u 帧', readU32(payload, 1));

    case 6 % ERROR
        if numel(payload) ~= 8, return; end
        item.code = readU16(payload, 1);
        item.detail = readU16(payload, 3);
        item.sample = readU32(payload, 5);
        app.data.errors(end+1, 1) = item;
        app.ui.messageLabel.Text = sprintf('STM32 错误 %u，detail=%u', item.code, item.detail);

    case 16 % COMMAND_ACK
        if numel(payload) ~= 8, return; end
        app.ui.messageLabel.Text = sprintf('命令 0x%02X：%s', payload(1), ...
            choose(payload(2) == 0, '成功', '被拒绝'));

    otherwise
        % Future packet types are ignored without stopping the callback.
end
end

function app = renderPlots(app)
if ~isempty(app.data.rawTime_s)
    latest = app.data.rawTime_s(end);
    first = latest - app.ui.windowField.Value;
    visible = app.data.rawTime_s >= first;
    visibleIndices = find(visible);
    maxPlotPoints = 2000;
    stride = max(1, ceil(numel(visibleIndices) / maxPlotPoints));
    plotIndices = visibleIndices(1:stride:end);
    if ~isempty(visibleIndices) && plotIndices(end) ~= visibleIndices(end)
        plotIndices(end+1) = visibleIndices(end);
    end
    for channel = 1:6
        app.ui.rawLines(channel).XData = app.data.rawTime_s(plotIndices);
        app.ui.rawLines(channel).YData = app.data.rawAdc(plotIndices, channel);
        app.ui.correctedLines(channel).XData = app.data.rawTime_s(plotIndices);
        app.ui.correctedLines(channel).YData = app.data.corrected(plotIndices, channel);
    end
    if latest > first
        xlim(app.ui.axes(1), [max(0, first), latest + eps]);
        xlim(app.ui.axes(2), [max(0, first), latest + eps]);
    end
end

if app.motionDirty
    motion = app.motion;
    ns = motion.stationCount;
    nv = motion.velocityCount;
    na = motion.accelerationCount;
    if motion.modelValid
        modelName = motion.modelDescription;
        drawEstimateWithModel(app.ui.axes(3), motion.eventTime_s(1:ns), ...
            motion.measuredTubePosition_m(1:ns), motion.modelTime_s, ...
            motion.modelDisplacement_m, '位移', modelName);
        drawEstimateWithModel(app.ui.axes(4), motion.velocityTime_s(1:nv), ...
            motion.velocity_mps(1:nv), motion.modelTime_s, ...
            motion.modelVelocity_mps, '速度', modelName);
        drawEstimateWithModel(app.ui.axes(5), motion.accelerationTime_s(1:na), ...
            motion.acceleration_mps2(1:na), motion.modelTime_s, ...
            motion.modelAcceleration_mps2, '加速度', modelName);
        drawEstimateWithModel(app.ui.axes(6), motion.accelerationTime_s(1:na), ...
            motion.force_N(1:na), motion.modelTime_s, ...
            motion.modelForce_N, '电磁阻力估算', modelName);
        drawEstimateWithModel(app.ui.axes(7), motion.accelerationTime_s(1:na), ...
            motion.power_W(1:na), motion.modelTime_s, ...
            motion.modelPower_W, '电磁功率估算', modelName);
        drawDissipationWithModel(app.ui.axes(8), ...
            motion.velocityTime_s(1:nv), nan(1, nv), ...
            motion.releaseReferencedDissipatedEnergy_J(1:nv), ...
            motion.modelTime_s, motion.modelDissipatedPower_J, ...
            motion.modelDissipatedBalance_J, modelName);
        drawEstimateWithModel(app.ui.axes(9), motion.mechanicalTime_s(1:nv), ...
            motion.releaseReferencedMechanicalEnergy_J(1:nv), ...
            motion.modelTime_s, ...
            motion.modelMechanicalEnergy_J, '机械能', modelName);
    else
        drawEstimate(app.ui.axes(3), motion.eventTime_s(1:ns), ...
            motion.displacement_m(1:ns), '位移');
        drawEstimate(app.ui.axes(4), motion.velocityTime_s(1:nv), ...
            motion.velocity_mps(1:nv), '速度');
        drawEstimate(app.ui.axes(5), motion.accelerationTime_s(1:na), ...
            motion.acceleration_mps2(1:na), '加速度');
        drawEstimate(app.ui.axes(6), motion.accelerationTime_s(1:na), ...
            motion.force_N(1:na), '电磁阻力估算');
        drawEstimate(app.ui.axes(7), motion.accelerationTime_s(1:na), ...
            motion.power_W(1:na), '电磁功率估算');
        drawDissipation(app.ui.axes(8), motion.accelerationTime_s(1:na), ...
            motion.dissipatedPower_J(1:na), motion.dissipatedBalance_J(1:na));
        drawEstimate(app.ui.axes(9), motion.mechanicalTime_s(1:nv), ...
            motion.mechanicalEnergy_J(1:nv), '机械能');
    end
    app.motionDirty = false;
end
drawnow limitrate nocallbacks;
end

function drawEstimate(axisHandle, x, y, quantity)
cla(axisHandle);
hold(axisHandle, 'on');
valid = isfinite(x) & isfinite(y);
x = x(valid); y = y(valid);
if ~isempty(x)
    scatter(axisHandle, x, y, 35, 'filled', 'DisplayName', '传感器离散测量点');
    if numel(x) >= 2
        [x, order] = sort(x);
        plot(axisHandle, x, y(order), '-', 'LineWidth', 1.3, ...
            'DisplayName', '分段模型估算曲线');
    end
    legend(axisHandle, 'Location', 'best');
end
grid(axisHandle, 'on');
title(axisHandle, [quantity '—时间']);
xlabel(axisHandle, 'Time (s)');
hold(axisHandle, 'off');
end

function drawEstimateWithModel(axisHandle, measuredTime, measuredValue, ...
        modelTime, modelValue, quantity, modelName)
cla(axisHandle);
hold(axisHandle, 'on');
validMeasured = isfinite(measuredTime) & isfinite(measuredValue);
if any(validMeasured)
    scatter(axisHandle, measuredTime(validMeasured), measuredValue(validMeasured), ...
        35, 'filled', 'DisplayName', '传感器离散测量点');
end
validModel = isfinite(modelTime) & isfinite(modelValue);
if any(validModel)
    plot(axisHandle, modelTime(validModel), modelValue(validModel), '-', ...
        'LineWidth', 1.5, 'DisplayName', modelName);
end
if any(validMeasured) || any(validModel)
    legend(axisHandle, 'Location', 'best');
end
grid(axisHandle, 'on');
title(axisHandle, [quantity '—时间']);
xlabel(axisHandle, 'Time (s)');
hold(axisHandle, 'off');
end

function drawDissipation(axisHandle, time, powerMethod, balanceMethod)
cla(axisHandle);
hold(axisHandle, 'on');
validPower = isfinite(time) & isfinite(powerMethod);
validBalance = isfinite(time) & isfinite(balanceMethod);
if any(validPower)
    scatter(axisHandle, time(validPower), powerMethod(validPower), 32, 'filled', ...
        'DisplayName', '功率积分离散点');
    if nnz(validPower) >= 2
        plot(axisHandle, time(validPower), powerMethod(validPower), '-', ...
            'DisplayName', '功率积分分段线');
    end
end
if any(validBalance)
    scatter(axisHandle, time(validBalance), balanceMethod(validBalance), 34, 'x', ...
        'DisplayName', '区间能量平衡');
    if nnz(validBalance) >= 2
        plot(axisHandle, time(validBalance), balanceMethod(validBalance), '--', ...
            'DisplayName', '能量平衡分段线');
    end
end
if any(validPower) || any(validBalance), legend(axisHandle, 'Location', 'best'); end
grid(axisHandle, 'on');
title(axisHandle, '电磁耗散能量—时间');
xlabel(axisHandle, 'Time (s)'); ylabel(axisHandle, 'J');
hold(axisHandle, 'off');
end

function drawDissipationWithModel(axisHandle, measuredTime, measuredPower, ...
        measuredBalance, modelTime, modelPower, modelBalance, modelName)
cla(axisHandle);
hold(axisHandle, 'on');
validMeasuredPower = isfinite(measuredTime) & isfinite(measuredPower);
validMeasuredBalance = isfinite(measuredTime) & isfinite(measuredBalance);
if any(validMeasuredPower)
    scatter(axisHandle, measuredTime(validMeasuredPower), ...
        measuredPower(validMeasuredPower), 32, 'filled', ...
        'DisplayName', '功率积分离散点');
end
if any(validMeasuredBalance)
    scatter(axisHandle, measuredTime(validMeasuredBalance), ...
        measuredBalance(validMeasuredBalance), 34, 'x', ...
        'DisplayName', '区间能量平衡离散点');
end
validModelPower = isfinite(modelTime) & isfinite(modelPower);
validModelBalance = isfinite(modelTime) & isfinite(modelBalance);
if any(validModelPower)
    plot(axisHandle, modelTime(validModelPower), modelPower(validModelPower), ...
        '-', 'LineWidth', 1.5, 'DisplayName', [modelName '：功率积分']);
end
if any(validModelBalance)
    plot(axisHandle, modelTime(validModelBalance), modelBalance(validModelBalance), ...
        '--', 'LineWidth', 1.3, 'DisplayName', [modelName '：能量平衡']);
end
if any(validMeasuredPower) || any(validMeasuredBalance) ...
        || any(validModelPower) || any(validModelBalance)
    legend(axisHandle, 'Location', 'best');
end
grid(axisHandle, 'on');
title(axisHandle, '电磁耗散能量—时间');
xlabel(axisHandle, 'Time (s)');
ylabel(axisHandle, 'J');
hold(axisHandle, 'off');
end

function motion = buildContinuousTrajectory(motion, mass_kg, gravity_mps2, ...
        tubeLength_m, firstStationDistance_m)
motion.modelValid = false;
count = min(motion.stationCount, numel(motion.position_m));
if count < 3 || ~isfinite(mass_kg) || mass_kg <= 0 ...
        || ~isfinite(gravity_mps2) || gravity_mps2 <= 0 ...
        || ~isfinite(firstStationDistance_m) ...
        || firstStationDistance_m <= 0 ...
        || firstStationDistance_m >= tubeLength_m
    return;
end

valid = motion.eventValid(1:count) ...
      & isfinite(motion.eventTime_s(1:count)) ...
      & isfinite(motion.position_m(1:count));
if nnz(valid) < 3
    return;
end
eventTime = double(motion.eventTime_s(1:count));
relativePosition = double(motion.position_m(1:count));
relativePosition = relativePosition - relativePosition(find(valid, 1));
tubePosition = firstStationDistance_m + relativePosition;
motion.measuredTubePosition_m(1:count) = tubePosition;
eventTime = eventTime(valid);
tubePosition = tubePosition(valid);
[eventTime, sortOrder] = sort(eventTime);
tubePosition = tubePosition(sortOrder);
if any(diff(eventTime) <= 0) || any(diff(tubePosition) <= 0) ...
        || tubePosition(1) <= 0 || tubePosition(end) >= tubeLength_m
    return;
end

meanSpeed = (tubePosition(end) - tubePosition(1)) ...
          / (eventTime(end) - eventTime(1));
if ~isfinite(meanSpeed) || meanSpeed <= 0
    return;
end

% Fit the terminal speed from all station times. For each candidate v_T,
% release time is the common offset between measured event time and the
% model travel time. Removing that offset makes the objective independent
% of the firmware sample-time origin.
lowerTerminalSpeed = max(1.0e-4, 0.02 * meanSpeed);
upperTerminalSpeed = max([20 * meanSpeed, ...
    10 * sqrt(2 * gravity_mps2 * tubeLength_m), 0.1]);
objective = @(logTerminalSpeed)linearDragTimingResidual( ...
    logTerminalSpeed, tubePosition, eventTime, gravity_mps2);
logTerminalSpeed = fminbnd(objective, log(lowerTerminalSpeed), ...
    log(upperTerminalSpeed));
terminalSpeed = exp(logTerminalSpeed);
travelTime = arrayfun(@(position_m)linearDragTimeAtPosition( ...
    position_m, terminalSpeed, gravity_mps2), tubePosition);
releaseTime = mean(eventTime - travelTime);
endTravelTime = linearDragTimeAtPosition( ...
    tubeLength_m, terminalSpeed, gravity_mps2);
if ~isfinite(releaseTime) || ~isfinite(endTravelTime) ...
        || endTravelTime <= 0
    return;
end

modelTime = linspace(releaseTime, releaseTime + endTravelTime, 500).';
elapsedTime = modelTime - releaseTime;
timeConstant = terminalSpeed / gravity_mps2;
exponentialTerm = exp(-elapsedTime / timeConstant);
modelPosition = terminalSpeed * (elapsedTime ...
    + timeConstant * expm1(-elapsedTime / timeConstant));
modelVelocity = terminalSpeed * (1 - exponentialTerm);
modelAcceleration = gravity_mps2 * exponentialTerm;
modelPosition(1) = 0;
modelPosition(end) = tubeLength_m;
modelVelocity(1) = 0;
modelAcceleration(1) = gravity_mps2;
modelForce = mass_kg * (gravity_mps2 - modelAcceleration);
modelPower = modelForce .* modelVelocity;
modelKinetic = 0.5 * mass_kg * modelVelocity.^2;
modelMechanical = modelKinetic ...
                - mass_kg * gravity_mps2 * modelPosition;
modelDissipatedPower = cumtrapz(modelTime, modelPower);
modelDissipatedBalance = mass_kg * gravity_mps2 * modelPosition ...
                       - modelKinetic;

% Re-reference discrete energy points to the actual release position. The
% firmware values intentionally retain their original station-relative
% definition and remain available in the saved result structure.
velocityCount = min([motion.velocityCount, count - 1, ...
    numel(motion.velocity_mps), numel(motion.velocityTime_s)]);
if velocityCount > 0
    midpointPosition = 0.5 * (tubePosition(1:velocityCount) ...
        + tubePosition(2:velocityCount+1));
    measuredVelocity = double(motion.velocity_mps(1:velocityCount));
    measuredKinetic = 0.5 * mass_kg * measuredVelocity.^2;
    motion.releaseReferencedMechanicalEnergy_J(1:velocityCount) = ...
        measuredKinetic - mass_kg * gravity_mps2 * midpointPosition;
    motion.releaseReferencedDissipatedEnergy_J(1:velocityCount) = ...
        mass_kg * gravity_mps2 * midpointPosition - measuredKinetic;
end

motion.modelValid = true;
motion.modelTime_s = modelTime;
motion.modelDisplacement_m = modelPosition;
motion.modelVelocity_mps = modelVelocity;
motion.modelAcceleration_mps2 = modelAcceleration;
motion.modelForce_N = modelForce;
motion.modelPower_W = modelPower;
motion.modelDissipatedPower_J = modelDissipatedPower;
motion.modelDissipatedBalance_J = modelDissipatedBalance;
motion.modelMechanicalEnergy_J = modelMechanical;
motion.modelDescription = '0.5 m 全管线性阻尼模型估算';
motion.modelTerminalVelocity_mps = terminalSpeed;
motion.modelTimeConstant_s = timeConstant;
motion.modelReleaseTime_s = releaseTime;
eventElapsedTime = eventTime - releaseTime;
modeledStationPosition = terminalSpeed * (eventElapsedTime ...
    + timeConstant * expm1(-eventElapsedTime / timeConstant));
stationResidual = modeledStationPosition - tubePosition;
motion.modelStationResidual_m(1:numel(stationResidual)) = stationResidual;
motion.modelFitRmse_m = sqrt(mean(stationResidual.^2));
end

function score = linearDragTimingResidual(logTerminalSpeed, position_m, ...
        eventTime_s, gravity_mps2)
terminalSpeed = exp(logTerminalSpeed);
travelTime = arrayfun(@(value)linearDragTimeAtPosition( ...
    value, terminalSpeed, gravity_mps2), position_m);
releaseTimeEstimate = eventTime_s - travelTime;
residual = releaseTimeEstimate - mean(releaseTimeEstimate);
score = sum(residual.^2);
end

function time_s = linearDragTimeAtPosition(position_m, terminalSpeed_mps, ...
        gravity_mps2)
if position_m == 0
    time_s = 0;
    return;
end
timeConstant = terminalSpeed_mps / gravity_mps2;
positionAtTime = @(timeValue)terminalSpeed_mps * (timeValue ...
    + timeConstant * expm1(-timeValue / timeConstant));
upperTime = max([2 * sqrt(2 * position_m / gravity_mps2), ...
    position_m / terminalSpeed_mps + 2 * timeConstant, 1.0e-3]);
while positionAtTime(upperTime) < position_m
    upperTime = 2 * upperTime;
end
time_s = fzero(@(timeValue)positionAtTime(timeValue) - position_m, ...
    [0, upperTime]);
end

function sendConfiguredCommand(fig, command)
if ~sendConfiguration(fig)
    return;
end
sendCommand(fig, command, uint8.empty(1,0));
end

function startExperiment(fig)
app = getappdata(fig, 'Exp1App');
if isempty(app.serial)
    uialert(fig, '请先连接串口。', '未连接');
    return;
end
if ~app.firmware.baselineValid
    uialert(fig, '当前没有有效基线。请先点击“基线校准”，等待状态变为 ARMED / 实验就绪。', ...
        '需要基线校准');
    return;
end
if ~ismember(app.firmware.state, [1 3 5])
    uialert(fig, sprintf('当前状态“%s”不能开始实验。', ...
        stateName(app.firmware.state)), '状态不允许');
    return;
end
if ~sendConfiguration(fig)
    return;
end

% Start with a fresh host-side acquisition while retaining the calibrated
% baseline. The firmware sample index is allowed to continue monotonically.
app = getappdata(fig, 'Exp1App');
app.data = emptyData();
app.motion = emptyMotion();
app.motionDirty = true;
app.resultRecoveryPending = false;
app.resultRecoveryRequested = false;
setappdata(fig, 'Exp1App', app);

if app.firmware.state == 1
    % STOP leaves a valid baseline in IDLE. CLEAR moves current firmware to
    % ARMED without invalidating that baseline.
    sendCommand(fig, hex2dec('84'), uint8.empty(1,0));
elseif app.firmware.state == 5
    sendCommand(fig, hex2dec('81'), uint8.empty(1,0));
end
sendCommand(fig, hex2dec('82'), uint8.empty(1,0));
end

function success = sendConfiguration(fig)
app = getappdata(fig, 'Exp1App');
success = false;
if isempty(app.serial)
    uialert(fig, '请先连接串口。', '未连接');
    return;
end
positions = double(app.ui.sensorTable.Data.Position_m).';
polarities = double(app.ui.sensorTable.Data.Polarity).';
if any(~isfinite(positions)) || any(~ismember(polarities, [-1 1]))
    uialert(fig, '位置必须为有限数，极性只能为 +1 或 -1。', '参数错误');
    return;
end
if strcmp(app.ui.modeDropdown.Value, '三对模式')
    stationPositions = 0.5 * (positions(1:2:end) + positions(2:2:end));
else
    stationPositions = positions;
end
if numel(unique(round(stationPositions * 1e6))) ~= numel(stationPositions)
    uialert(fig, '各测量站位置必须不同；三对模式允许同一对的两个传感器位置相同。', '参数错误');
    return;
end

mode = uint8(strcmp(app.ui.modeDropdown.Value, '六独立模式'));
payload = [mode, uint8(app.ui.rawStreamCheck.Value), ...
    packU16(uint16(app.ui.decimationField.Value)), ...
    packF32(single(app.ui.massField.Value)), packF32(single(9.80665)), ...
    packF32(single(positions)), reshape(typecast(int8(polarities), 'uint8'), 1, []), ...
    packF32(single(app.ui.sigmaField.Value)), ...
    packU16(uint16(app.ui.minimumDeltaField.Value)), ...
    packU16(uint16(app.ui.hysteresisField.Value))];
if numel(payload) ~= 50
    uialert(fig, '内部 SET_CONFIG 长度错误。', '软件错误');
    return;
end
sendCommand(fig, hex2dec('85'), payload);
success = true;
end

function sendCommand(fig, command, payload)
app = getappdata(fig, 'Exp1App');
if isempty(app.serial)
    uialert(fig, '请先连接串口。', '未连接');
    return;
end
frame = protocolParser("encode", uint8(command), app.txSequence, payload);
try
    write(app.serial, frame, "uint8");
    app.txSequence = app.txSequence + 1;
    app.ui.messageLabel.Text = sprintf('已发送命令 0x%02X', command);
    setappdata(fig, 'Exp1App', app);
catch errorInfo
    uialert(fig, errorInfo.message, '命令发送失败');
end
end

function app = sendAutomaticResultRequest(app)
if ~app.resultRecoveryPending || app.resultRecoveryRequested ...
        || isempty(app.serial) || ~isvalid(app.serial)
    return;
end
frame = protocolParser("encode", uint8(hex2dec('86')), ...
    app.txSequence, uint8.empty(1,0));
try
    write(app.serial, frame, "uint8");
    app.txSequence = app.txSequence + 1;
    app.resultRecoveryPending = false;
    app.resultRecoveryRequested = true;
    app.ui.messageLabel.Text = '实验完成；已自动请求重发运动结果';
catch errorInfo
    app.resultRecoveryPending = false;
    app.ui.messageLabel.Text = ['自动补取结果失败：' errorInfo.message];
end
end

function clearData(fig)
app = getappdata(fig, 'Exp1App');
app.data = emptyData();
app.motion = emptyMotion();
app.motionDirty = true;
app.resultRecoveryPending = false;
app.resultRecoveryRequested = false;
for channel = 1:6
    app.ui.rawLines(channel).XData = nan;
    app.ui.rawLines(channel).YData = nan;
    app.ui.correctedLines(channel).XData = nan;
    app.ui.correctedLines(channel).YData = nan;
end
for index = 3:9, cla(app.ui.axes(index)); grid(app.ui.axes(index), 'on'); end
setappdata(fig, 'Exp1App', app);
if ~isempty(app.serial)
    sendCommand(fig, hex2dec('84'), uint8.empty(1,0));
end
end

function saveCsv(fig)
app = getappdata(fig, 'Exp1App');
if isempty(app.data.rawTime_s)
    uialert(fig, '当前没有可保存的原始数据。', '保存 CSV');
    return;
end
[file, path] = uiputfile('*.csv', '保存实验一数据', 'exp1_raw.csv');
if isequal(file, 0), return; end
raw = table(app.data.rawTime_s, 'VariableNames', {'Time_s'});
for channel = 1:6
    raw.(sprintf('Hall%d_ADC', channel)) = app.data.rawAdc(:, channel);
    raw.(sprintf('Hall%d_Corrected', channel)) = app.data.corrected(:, channel);
end
writetable(raw, fullfile(path, file));

[~, base, ~] = fileparts(file);
motion = app.motion;
rowCount = 6;
results = table((1:rowCount).', 'VariableNames', {'Index'});
results.SensorPosition_m = padColumn(motion.position_m, rowCount);
results.TubePositionFromTop_m = padColumn( ...
    motion.measuredTubePosition_m, rowCount);
results.EventTime_s = padColumn(motion.eventTime_s, rowCount);
results.Displacement_m = padColumn(motion.displacement_m, rowCount);
results.EventValid = padColumn(double(motion.eventValid), rowCount);
results.EventReason = padColumn(double(motion.eventReason), rowCount);
results.VelocityTime_s = padColumn(motion.velocityTime_s, rowCount);
results.Velocity_mps = padColumn(motion.velocity_mps, rowCount);
results.AccelerationTime_s = padColumn(motion.accelerationTime_s, rowCount);
results.Acceleration_mps2 = padColumn(motion.acceleration_mps2, rowCount);
results.ElectromagneticForceEstimated_N = padColumn(motion.force_N, rowCount);
results.ElectromagneticPowerEstimated_W = padColumn(motion.power_W, rowCount);
results.DissipatedEnergyPower_J = padColumn(motion.dissipatedPower_J, rowCount);
results.DissipatedEnergyBalance_J = padColumn(motion.dissipatedBalance_J, rowCount);
results.MechanicalEnergyTime_s = padColumn(motion.mechanicalTime_s, rowCount);
results.MechanicalEnergy_J = padColumn(motion.mechanicalEnergy_J, rowCount);
results.ReleaseReferencedMechanicalEnergy_J = padColumn( ...
    motion.releaseReferencedMechanicalEnergy_J, rowCount);
results.ReleaseReferencedDissipatedEnergy_J = padColumn( ...
    motion.releaseReferencedDissipatedEnergy_J, rowCount);
writetable(results, fullfile(path, [base '_results.csv']));
app.ui.messageLabel.Text = 'CSV 原始数据与离散结果已保存';
setappdata(fig, 'Exp1App', app);
end

function saveMat(fig)
app = getappdata(fig, 'Exp1App');
[file, path] = uiputfile('*.mat', '保存实验一数据', 'exp1_data.mat');
if isequal(file, 0), return; end
data = app.data;
motion = app.motion;
baseline = app.baseline;
threshold = app.threshold;
parserDiagnostics = app.parser;
firmwareDiagnostics = app.firmware;
save(fullfile(path, file), 'data', 'motion', 'baseline', 'threshold', ...
    'parserDiagnostics', 'firmwareDiagnostics');
app.ui.messageLabel.Text = 'MAT 数据已保存';
setappdata(fig, 'Exp1App', app);
end

function column = padColumn(values, rowCount)
column = nan(rowCount, 1);
values = reshape(double(values), [], 1);
count = min(rowCount, numel(values));
column(1:count) = values(1:count);
end

function name = stateName(state)
names = {'未初始化', '空闲', '基线校准中', 'ARMED / 实验就绪', ...
         '实验运行中', '实验完成', '错误'};
if state >= 0 && state < numel(names), name = names{state + 1};
else, name = sprintf('未知状态 %d', state); end
end

function value = choose(condition, trueValue, falseValue)
if condition, value = trueValue; else, value = falseValue; end
end

function value = readU16(bytes, firstIndex)
value = uint16(bytes(firstIndex)) + bitshift(uint16(bytes(firstIndex+1)), 8);
end

function value = readU32(bytes, firstIndex)
value = uint32(bytes(firstIndex)) ...
    + bitshift(uint32(bytes(firstIndex+1)), 8) ...
    + bitshift(uint32(bytes(firstIndex+2)), 16) ...
    + bitshift(uint32(bytes(firstIndex+3)), 24);
end

function value = readF32(bytes, firstIndex)
raw = uint8(bytes(firstIndex:firstIndex+3));
if isBigEndianHost(), raw = fliplr(raw); end
value = double(typecast(raw, 'single'));
end

function values = readF32Vector(bytes, firstIndex, count)
values = zeros(1, count);
for index = 1:count
    values(index) = readF32(bytes, firstIndex + 4*(index-1));
end
end

function bytes = packU16(value)
value = uint16(value);
bytes = uint8([bitand(value, 255), bitand(bitshift(value, -8), 255)]);
end

function bytes = packF32(values)
values = single(values);
if isBigEndianHost(), values = swapbytes(values); end
bytes = reshape(typecast(values, 'uint8'), 1, []);
end

function result = isBigEndianHost
[~, ~, endian] = computer;
result = endian == 'B';
end

function onClose(fig)
if ~isvalid(fig), return; end
app = getappdata(fig, 'Exp1App');
if ~isempty(app) && isfield(app, 'pollTimer')
    stopPollTimer(app.pollTimer);
end
if ~isempty(app) && isfield(app, 'serial') && ~isempty(app.serial)
    try
        delete(app.serial);
    catch
        % Closing must still succeed if the device was unplugged.
    end
end
delete(fig);
end

function stopPollTimer(pollTimer)
if isempty(pollTimer)
    return;
end
try
    if isvalid(pollTimer)
        stop(pollTimer);
        delete(pollTimer);
    end
catch
    % Cleanup must remain safe during unplug and MATLAB shutdown.
end
end

function runEmbeddedProtocolSelfTest
assert(protocolParser("crc", uint8('123456789')) == hex2dec('29B1'));

first = protocolParser("encode", hex2dec('80'), uint32(10), uint8.empty(1,0));
second = protocolParser("encode", hex2dec('86'), uint32(11), uint8([1 2 3]));
state = protocolParser("init");
[state, packetsA] = protocolParser("feed", state, ...
    [uint8([0 17 165]), first(1:5)]);
assert(isempty(packetsA));
[state, packetsB] = protocolParser("feed", state, [first(6:end), second]);
assert(numel(packetsB) == 2);
assert(packetsB{1}.type == hex2dec('80'));
assert(packetsB{1}.sequence == 10);
assert(packetsB{2}.type == hex2dec('86'));
assert(isequal(packetsB{2}.payload, uint8([1 2 3])));
assert(state.packetLoss == 0);

bad = first;
bad(end) = bitxor(bad(end), uint8(1));
third = protocolParser("encode", hex2dec('81'), uint32(14), uint8.empty(1,0));
[state, packetsC] = protocolParser("feed", state, [bad, third]);
assert(isscalar(packetsC));
assert(packetsC{1}.type == hex2dec('81'));
assert(state.crcErrors == 1);
assert(state.packetLoss == 2);

motion = emptyMotion();
motion.stationCount = 3;
motion.velocityCount = 2;
motion.accelerationCount = 1;
motion.position_m(1:3) = [0.0, 0.2, 0.4];
testGravity = 9.80665;
testTerminalSpeed = 0.205;
testTubePosition = [0.08, 0.28, 0.48];
testReleaseTime = 2.0;
motion.eventTime_s(1:3) = testReleaseTime + arrayfun( ...
    @(position_m)linearDragTimeAtPosition( ...
    position_m, testTerminalSpeed, testGravity), testTubePosition);
motion.eventValid(1:3) = true;
motion.velocityTime_s(1:2) = 0.5 * ( ...
    motion.eventTime_s(1:2) + motion.eventTime_s(2:3));
motion.velocity_mps(1:2) = diff(testTubePosition) ...
    ./ diff(motion.eventTime_s(1:3));
motion.accelerationTime_s(1) = mean(motion.velocityTime_s(1:2));
motion.acceleration_mps2(1) = diff(motion.velocity_mps(1:2)) ...
    / diff(motion.velocityTime_s(1:2));
motion = buildContinuousTrajectory( ...
    motion, 0.05, testGravity, 0.5, 0.08);
assert(motion.modelValid);
assert(abs(motion.modelDisplacement_m(1)) < 1.0e-6);
assert(abs(motion.modelDisplacement_m(end) - 0.5) < 1.0e-5);
assert(numel(motion.modelTime_s) == 500);
assert(abs(motion.modelVelocity_mps(1)) < 1.0e-12);
assert(all(diff(motion.modelVelocity_mps) >= 0));
assert(abs(motion.modelTerminalVelocity_mps - testTerminalSpeed) < 1.0e-4);
assert(abs(motion.modelAcceleration_mps2(1) - testGravity) < 1.0e-12);
assert(all(diff(motion.modelAcceleration_mps2) <= 0));
assert(abs(motion.modelForce_N(1)) < 1.0e-12);
assert(all(diff(motion.modelForce_N) >= 0));
assert(max(abs(motion.measuredTubePosition_m(1:3) ...
    - testTubePosition)) < 1.0e-12);
assert(abs(motion.modelReleaseTime_s - testReleaseTime) < 1.0e-4);
modeledAtStations = interp1(motion.modelTime_s, ...
    motion.modelDisplacement_m, motion.eventTime_s(1:3));
assert(max(abs(modeledAtStations - testTubePosition)) < 1.0e-4);
assert(all(isfinite(motion.modelDissipatedPower_J)));
assert(max(abs(motion.modelDissipatedPower_J ...
    - motion.modelDissipatedBalance_J)) < 2.0e-5);
testFigure = uifigure('Visible', 'off');
testGrid = uigridlayout(testFigure, [1 2]);
testAxisA = uiaxes(testGrid);
testAxisB = uiaxes(testGrid);
drawEstimateWithModel(testAxisA, motion.eventTime_s(1:3), ...
    motion.measuredTubePosition_m(1:3), motion.modelTime_s, ...
    motion.modelDisplacement_m, '位移', motion.modelDescription);
drawDissipationWithModel(testAxisB, motion.accelerationTime_s(1), ...
    motion.dissipatedPower_J(1), motion.dissipatedBalance_J(1), ...
    motion.modelTime_s, motion.modelDissipatedPower_J, ...
    motion.modelDissipatedBalance_J, motion.modelDescription);
delete(testFigure);
fprintf('Embedded Experiment 1 protocol tests passed.\n');
end

function varargout = protocolParser(action, varargin)
% Stateful little-endian packet encoder and stream parser embedded in the GUI.
action = lower(string(action));
switch action
    case "init"
        state.buffer = uint8.empty(1, 0);
        state.crcErrors = uint64(0);
        state.lengthErrors = uint64(0);
        state.versionErrors = uint64(0);
        state.packetLoss = uint64(0);
        state.hasExpectedSequence = false;
        state.expectedSequence = 0;
        varargout{1} = state;

    case "feed"
        validateattributes(varargin{1}, {'struct'}, {'scalar'});
        state = varargin{1};
        incoming = reshape(uint8(varargin{2}), 1, []);
        state.buffer = [state.buffer, incoming];
        packets = cell(0, 1);

        while true
            if numel(state.buffer) < 2
                break;
            end

            headerIndex = strfind(state.buffer, ...
                uint8([hex2dec('A5'), hex2dec('5A')]));
            if isempty(headerIndex)
                if state.buffer(end) == hex2dec('A5')
                    state.buffer = state.buffer(end);
                else
                    state.buffer = uint8.empty(1, 0);
                end
                break;
            end
            if headerIndex(1) > 1
                state.buffer(1:headerIndex(1)-1) = [];
            end
            if numel(state.buffer) < 10
                break;
            end

            payloadLength = double(parserReadU16LE(state.buffer, 5));
            if payloadLength > 300
                state.lengthErrors = state.lengthErrors + 1;
                state.buffer(1) = [];
                continue;
            end
            packetLength = 12 + payloadLength;
            if numel(state.buffer) < packetLength
                break;
            end

            candidate = state.buffer(1:packetLength);
            receivedCrc = parserReadU16LE(candidate, 11 + payloadLength);
            calculatedCrc = protocolCrc16(candidate(3:10 + payloadLength));
            if receivedCrc ~= calculatedCrc
                state.crcErrors = state.crcErrors + 1;
                state.buffer(1) = [];
                continue;
            end
            if candidate(3) ~= 1
                state.versionErrors = state.versionErrors + 1;
                state.buffer(1:packetLength) = [];
                continue;
            end
            state.buffer(1:packetLength) = [];

            packet.version = candidate(3);
            packet.type = candidate(4);
            packet.payloadLength = uint16(payloadLength);
            packet.sequence = parserReadU32LE(candidate, 7);
            packet.payload = candidate(11:10 + payloadLength);

            sequenceValue = double(packet.sequence);
            if state.hasExpectedSequence
                gap = mod(sequenceValue - state.expectedSequence, 2^32);
                if gap > 0 && gap < 2^31
                    state.packetLoss = state.packetLoss + uint64(gap);
                end
            end
            state.expectedSequence = mod(sequenceValue + 1, 2^32);
            state.hasExpectedSequence = true;
            packets{end+1, 1} = packet; %#ok<AGROW>
        end

        varargout{1} = state;
        varargout{2} = packets;

    case "encode"
        packetType = uint8(varargin{1});
        sequence = uint32(varargin{2});
        payload = reshape(uint8(varargin{3}), 1, []);
        if numel(payload) > 300
            error('exp1:PayloadTooLarge', 'Payload cannot exceed 300 bytes.');
        end
        body = [uint8(1), packetType, parserPackU16LE(uint16(numel(payload))), ...
                parserPackU32LE(sequence), payload];
        frame = [uint8([hex2dec('A5'), hex2dec('5A')]), body, ...
                 parserPackU16LE(protocolCrc16(body))];
        varargout{1} = frame;

    case "crc"
        varargout{1} = protocolCrc16(reshape(uint8(varargin{1}), 1, []));

    otherwise
        error('exp1:UnknownParserAction', 'Unknown parser action: %s', action);
end
end

function value = parserReadU16LE(bytes, firstIndex)
value = uint16(bytes(firstIndex)) + bitshift(uint16(bytes(firstIndex + 1)), 8);
end

function value = parserReadU32LE(bytes, firstIndex)
value = uint32(bytes(firstIndex)) ...
      + bitshift(uint32(bytes(firstIndex + 1)), 8) ...
      + bitshift(uint32(bytes(firstIndex + 2)), 16) ...
      + bitshift(uint32(bytes(firstIndex + 3)), 24);
end

function bytes = parserPackU16LE(value)
value = uint16(value);
bytes = uint8([bitand(value, 255), bitand(bitshift(value, -8), 255)]);
end

function bytes = parserPackU32LE(value)
value = uint32(value);
bytes = uint8([bitand(value, 255), ...
               bitand(bitshift(value, -8), 255), ...
               bitand(bitshift(value, -16), 255), ...
               bitand(bitshift(value, -24), 255)]);
end

function crc = protocolCrc16(bytes)
crc = uint16(hex2dec('FFFF'));
for value = reshape(uint8(bytes), 1, [])
    crc = bitxor(crc, bitshift(uint16(value), 8));
    for bit = 1:8
        if bitand(crc, uint16(hex2dec('8000'))) ~= 0
            crc = bitxor(bitshift(crc, 1), uint16(hex2dec('1021')));
        else
            crc = bitshift(crc, 1);
        end
    end
end
end
