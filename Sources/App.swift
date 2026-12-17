import SwiftUI
import AppKit
import CoreImage

private let teal = Color(red:0.29,green:0.87,blue:0.79)
private let coral = Color(red:1,green:0.36,blue:0.35)
private let panel = Color(red:0.103,green:0.119,blue:0.143)
private let sky = Color(red:0.44,green:0.70,blue:1.0)
private let amber = Color(red:1,green:0.72,blue:0.29)
private let ink = Color(red:0.049,green:0.058,blue:0.073)
private let number = Font.system(size:12,weight:.medium,design:.monospaced)
private let muted = Color(white:0.70)
private let mono = Font.system(size:13,weight:.medium,design:.monospaced)

// A new picture should only redraw the video surface, not the whole dashboard.
@MainActor final class PreviewImage: ObservableObject {
    @Published var picture:CGImage?
    private lazy var context=CIContext(options:[.cacheIntermediates:false])
    func display(_ buffer:CVPixelBuffer) -> Bool {
        let src=CIImage(cvPixelBuffer:buffer)
        let scale=min(1,960/src.extent.width)
        let scaled=src.transformed(by:CGAffineTransform(scaleX:scale,y:scale))
        guard let frame=context.createCGImage(scaled,from:scaled.extent) else {return false}
        picture=frame
        return true
    }
    func clear() {
        if picture != nil {picture=nil}
    }
}

struct SourceInfo: Equatable {
    var locked=false
    var details=""
    var link=""
    var temp:String?
    init(_ source:DNVideo = DNVideo()) {
        locked=source.locked != 0
        link=source.link.map{String(cString:$0)} ?? ""
        if source.temperatureValid != 0 {temp="\(source.temperature)°C"}
        let parts:[String?]=[source.sampling.map{String(cString:$0)},source.depth>0 ? "\(source.depth) bit":nil,
                             source.color.map{String(cString:$0)},source.range.map{String(cString:$0)}]
        details=parts.compactMap{$0}.joined(separator:"  ·  ")
    }
}
@MainActor final class MeterDisplay:ObservableObject {
    @Published var levels=AudioLevels()
    func clear() {if levels != AudioLevels() {levels=AudioLevels()} }
    func read(_ m:DNMeters,_ peaks:DNPeaks, now:Double) {
        if m.state != 1 || m.filling != 0 || m.recovering != 0 { clear(); return }
        var next=levels
        next.update(time:now,l:m.left,r:m.right,lPeak:peaks.left,rPeak:peaks.right)
        if next != levels {levels=next}
    }
}
@MainActor final class Console: ObservableObject {
    @Published var device = "DNxIQ"
    @Published var port = ""
    @Published var audio = ""
    @Published var format = ""
    @Published var problem = ""
    @Published var rate = 10
    @Published var recommended = 10
    @Published var previewing=false // continuous local capture, independent of the display switch
    @Published private(set) var previewEnabled=true
    private(set) var windowVisible=true
    private var showingVideo:Bool {windowVisible && previewEnabled}
    let image=PreviewImage()
    @Published var previewError=false
    @Published var recovery:Int32=0
    private var goLiveAfterPreview=false
    @Published var key = ""
    @Published var status: SessionStatus = .standby
    @Published var notice = ""
    @Published var active = false
    @Published var test = false
    @Published var stopping = false
    @Published var elapsed = 0.0
    @Published var measured = 0.0
    private(set) var average = 0.0
    @Published var signalInfo=SourceInfo()
    @Published var interval = 0.0
    @Published var interruptions:Int32=0
    let meters=MeterDisplay()
    private(set) var traffic=Traffic(capacity:dn_buffer_capacity(),seconds:dn_buffer_seconds())
    private var refresh=true
    var live:Bool {active && !test}
    var bufferWarning:Bool {live && traffic.warning}
    @Published var filled = 0.0
    @Published var filling = false
    @Published var frames: Int64 = 0
    private var session: OpaquePointer?
    private var mode: UInt32 = 0
    private var activity: NSObjectProtocol?
    private var timer: Timer?
    private var nextMeterUpdate=0.0
    private let store=KeyStore()
    @Published var saved = false
    @Published var keyMessage = ""
    var validKey: Bool { KeyStore.valid(key) }
    func loadKey() {
        do {
            if let savedKey=try store.read() {
                key=savedKey
                saved=true
                keyMessage=L("Saved key loaded.")
            }
        } catch {
            saved=true
            keyMessage=L("Could not read the saved key.")
        }
    }
    func saveKey() {
        do {
            try store.save(key)
            saved=true
            keyMessage=L("Key saved.")
        } catch { keyMessage=L("Could not save the key.") }
    }
    func deleteKey() {
        do {
            try store.remove()
            saved=false
            key=""
            keyMessage=L("Saved key deleted.")
        } catch {keyMessage=L("Could not delete the saved key.")}
    }
    var ready: Bool { problem.isEmpty && !format.isEmpty && !active }
    var clock: String {
        let sec = Int(elapsed)
        return String(format:"%02d:%02d:%02d",sec/3600,(sec/60)%60,sec%60)
    }
    func scan() {
        guard !active else {return}
        let i=dn_input()
        device=String(cString:i.device)
        port=L(String(cString:i.port))
        audio=L(String(cString:i.audio))
        format=String(cString:i.format)
        problem=L(String(cString:i.problem))
        signalInfo=SourceInfo(i.video)
        recommended=Int(i.recommended)
        if mode != i.mode {rate=recommended}
        mode=i.mode
        status = problem.isEmpty ? .standby:.checkInput
        notice=""
        reset()
    }
    func reset() {
        elapsed=0; measured=0; average=0; interval=0
        frames=0; filled=0; interruptions=0; meters.clear()
        traffic=Traffic(capacity:dn_buffer_capacity(),seconds:dn_buffer_seconds(),rate:rate,sending:live)
        refresh=true
    }
    func confirmedLive() {
        if previewing && active {
            goLiveAfterPreview=true
            stop()
        } else { start(local:false) }
    }
    func start(local: Bool, continuous:Bool=false) {
        guard ready, local || validKey else {return}
        let handle = local ? dn_create(mode,Int32(rate),continuous ? 1:0,nil) :
            key.withCString { dn_create(mode,Int32(rate),0,$0) }
        guard let handle else {notice=L("Could not start the session.");return}
        test=local
        previewing=local && continuous
        if previewing {previewEnabled=true}
        image.clear()
        previewError=false
        recovery=0
        session=handle
        active=true
        reset()
        stopping=false
        status=local ? .preparing:.connecting
        notice=""
        activity=ProcessInfo.processInfo.beginActivity(options:[.userInitiated,.idleSystemSleepDisabled], reason:L("DNxIQ capture"))
        updateMonitoring()
        dn_start(handle)
    }
    func setPreviewEnabled(_ enabled:Bool) {
        guard previewEnabled != enabled else {return}
        previewEnabled=enabled
        updateMonitoring()
    }
    func setWindowVisible(_ visible:Bool) {
        guard windowVisible != visible else {return}
        windowVisible=visible
        updateMonitoring()
        if visible {poll()}
    }
    private func updateMonitoring() {
        guard let s=session else {return}
        dn_set_monitoring(s,showingVideo ? 1:0,windowVisible ? 1:0)
        refresh=true
        if !windowVisible {meters.clear(); _=dn_take_peaks(s)}
        if !showingVideo {
            image.clear()
            previewError=false
        }
        timer?.invalidate()
        nextMeterUpdate=0
        // While hidden, sample counters for history and check completion once
        // per second. No decode, SDK metadata reads or view updates are needed.
        let period=showingVideo ? 0.075 : (windowVisible ? 0.25 : 1.0)
        let t = Timer(timeInterval:period,repeats:true) { [weak self] _ in
            Task { @MainActor in self?.poll() }
        }
        t.tolerance=period*0.1
        timer=t
        RunLoop.main.add(t,forMode:.common)
    }
    func poll() {
        guard let s=session else {return}
        let m=dn_meters(s)
        let now=ProcessInfo.processInfo.systemUptime
        let warning=traffic.warning, severe=traffic.severe
        let sampled=traffic.update(at:now,frames:m.frames,bytes:m.bytes,sent:m.sentBytes,
                                   queued:m.pendingBytes,age:m.sendWait,ending:m.state>=2)
        if m.state<2 && !windowVisible {return}
        if m.recovering != 0 {
            image.clear()
        } else if showingVideo, let buffer=dn_copy_preview(s) {
            let failed = !image.display(buffer)
            if failed != previewError {previewError=failed}
        } else if showingVideo && m.previewError != 0 && !previewError {
            previewError=true
        }
        if now>=nextMeterUpdate || m.recovering != recovery || m.filling != 0 {
            nextMeterUpdate=now+0.13
            meters.read(m,dn_take_peaks(s),now:now)
        }
        let changed=m.recovering != recovery || (m.filling != 0) != filling ||
                    warning != traffic.warning || severe != traffic.severe ||
                    (m.frames>0 && frames==0) || (m.state==1 && (status == .preparing || status == .connecting))
        guard sampled || changed || refresh || m.state>=2 else {return}
        refresh=false
        interval=m.keyInterval
        frames=m.frames; elapsed=m.duration; filled=Double(m.gaps)/48000
        interruptions=m.interruptions
        if let source=m.audioSource {audio=L(String(cString:source))}
        if let source=m.port {port=L(String(cString:source))}
        if m.port != nil && m.state<2 {signalInfo=SourceInfo(m.video)}
        recovery=m.recovering
        filling=m.filling != 0
        average=elapsed>0 ? Double(m.bytes)*8e-6/elapsed:0
        if m.state>=2 {measured=average}
        else {measured=traffic.points.last?.video ?? 0}
        if !stopping && m.recovering != 0 { status=m.recovering==2 ? .waitingForFormat:.waitingForInput }
        else if m.state==1 && !stopping {
            status=previewing ? (previewEnabled ? .previewing:.monitoring) : test ? .testing:.streaming
        }
        if m.state>=2 {
            let issue = L(String(cString:m.problem))
            let stopped=stopping
            let wasPreview=previewing
            let transition=goLiveAfterPreview
            goLiveAfterPreview=false
            close()
            if transition && m.state==2 {
                start(local:false)
                return
            }
            if m.state==3 {status = .error;notice=issue}
            else if test && !stopped {
                status = .testComplete
                notice=LF("Local only  ·  %lld video frames  ·  %lld AAC packets", frames, m.audioPackets)
            } else {
                status = .stopped
                notice=wasPreview ? L("Preview ended.") : test ? L("Test canceled.") : L("Stream stopped. Check the stream status in YouTube Studio.")
            }
        }
    }
    func stop() {
        if let s=session {stopping=true;status = .stopping;dn_stop(s)}
    }
    func close() {
        timer?.invalidate(); timer=nil
        if let s=session {dn_release(s);session=nil}
        if let a=activity {ProcessInfo.processInfo.endActivity(a); activity=nil}
        image.clear(); previewing=false; recovery=0; previewError=false
        active=false; stopping=false; filling=false; meters.clear()
    }
}

private struct PreviewScreen: View {
    @ObservedObject var c:Console
    @ObservedObject var image:PreviewImage
    private var inputMessage:String {
        if !c.active {return L("Check your video before streaming")}
        switch c.recovery {
        case 1: return L("Waiting for an input signal")
        case 2: return LF("Switch the input to %@", c.format)
        case 3: return L("Resuming video")
        default:
            if !c.previewEnabled {return L("Preview is off")}
            return c.previewError ? L("Could not decode preview") : L("Waiting for video")
        }
    }
    var body:some View {
        ZStack {
            Color(red:0.016,green:0.020,blue:0.029)
            if let picture=image.picture, c.recovery==0, !c.previewError {
                Image(decorative:picture,scale:1).resizable().aspectRatio(contentMode:.fit)
            } else {
                VStack(spacing:12) {
                    Image(systemName:!c.active ? "play.rectangle" : c.previewEnabled || c.recovery != 0 ? "waveform.path.ecg" : "eye.slash")
                        .font(.system(size:32,weight:.light)).foregroundStyle(c.active ? teal:muted)
                    Text(inputMessage).font(.system(size:13)).foregroundStyle(muted)
                    if !c.active {
                        Button(L("Start Preview")) { c.start(local:true,continuous:true) }
                            .disabled(!c.ready).controlSize(.large)
                    } else if !c.previewEnabled && c.recovery==0 && c.status == .streaming {
                        Text(L("Video and audio are still streaming")).font(.caption).foregroundStyle(muted)
                    }
                }
            }
        }
        .frame(width:512,height:288).clipShape(RoundedRectangle(cornerRadius:10)).overlay(RoundedRectangle(cornerRadius:10).stroke(.white.opacity(0.09)))
    }
}

private extension View {
    func surface() -> some View {
        self.padding(.horizontal,16).background(panel,in:RoundedRectangle(cornerRadius:11))
            .overlay(RoundedRectangle(cornerRadius:11).stroke(.white.opacity(0.055)))
    }
}

private struct Stereo:View {
    @ObservedObject var display:MeterDisplay
    let source:String
    let filling:Bool
    let gap:Double
    let monitoring:Bool
    private func meter(_ label:String,_ ch:ChannelPeak) -> some View {
        HStack(spacing:8) {
            Text(label).font(number).foregroundStyle(muted)
            Canvas {ctx,size in
                // -60 to 0 dBFS, changing to amber at -12 dB and red at -3 dB.
                let count=60
                let step=size.width/CGFloat(count)
                let live=ChannelPeak.fraction(ch.level)*Double(count)
                let mark=ChannelPeak.fraction(ch.held)*Double(count)
                for i in 0..<count {
                    let tint:Color=i>=57 ? coral : i>=48 ? amber:teal
                    let rect=CGRect(x:CGFloat(i)*step,y:0,width:max(1,step-1),height:size.height)
                    let held=mark>0 && i==min(count-1,Int(mark))
                    let color=held ? (ch.atLimit ? coral:.white):tint.opacity(Double(i)<live ? 0.94:0.15)
                    ctx.fill(Path(rect),with:.color(color))
                }
            }.frame(height:10)
            Text(!monitoring ? "—" : ch.held<0.001 ? "−∞":String(format:"%.1f",ChannelPeak.db(ch.held)))
                .font(number).foregroundStyle(ch.atLimit ? coral:Color.white)
                .frame(width:43,alignment:.trailing)
        }
    }
    var body:some View {
        let levels=display.levels
        VStack(alignment:.leading,spacing:8) {
            HStack(spacing:8) {
                Image(systemName:"waveform").foregroundStyle(teal)
                Text(L("Audio input")).fontWeight(.semibold)
                Text(source.isEmpty ? "—":source).foregroundStyle(muted)
                Spacer()
                if filling {Text(L("Filling gaps")).foregroundStyle(amber)}
                else if levels.atLimit {Text(L("Near clip")).foregroundStyle(coral)}
                else if levels.quiet {Text(L("Quiet for 10 s")).foregroundStyle(amber)}
                else {Text("48 kHz  ·  2 ch").font(number).foregroundStyle(muted)}
            }
            VStack(spacing:4) {
                HStack(spacing:8) {
                    Text("L").font(number).hidden()
                    GeometryReader {g in
                        ForEach([-60,-48,-36,-24,-18,-12,-6,0],id:\.self) {db in
                            Text(String(db)).font(.system(size:10,design:.monospaced))
                                .position(x:g.size.width*CGFloat(60+db)/60,y:6)
                        }
                    }.frame(height:12)
                    Text("dBFS").font(.system(size:10)).frame(width:43,alignment:.trailing)
                }.foregroundStyle(muted)
                meter("L",levels.left)
                meter("R",levels.right)
            }.help(L("Input PCM sample peaks from −60 to 0 dBFS. The white markers and values hold peaks for about 2 seconds."))
            HStack {
                Text("AAC  ·  44.1 kHz  ·  128 kbps")
                Spacer()
                Text(LF("Silence added  %.2f s",gap)).foregroundStyle(gap>0.02 ? amber:muted)
            }.foregroundStyle(muted).font(.system(size:11)).monospacedDigit()
        }.frame(height:136).surface()
    }
}

// A bounded, non-animated plot. Horizontal distances use actual sample times,
// so a delayed timer never turns a single measurement into multiple samples.
private struct Trace:View {
    let points:[Traffic.Point]
    let target:Double
    let cache:Bool
    let scale:Double
    let cursor:Double?
    var body:some View {
        Canvas {ctx,size in
            let w=size.width, h=size.height
            func y(_ v:Double) -> CGFloat { h-2-(h-4)*min(1,max(0,v/scale)) }
            var grid=Path()
            for k in 0...4 {
                let x=w*CGFloat(k)/4
                grid.move(to:CGPoint(x:x,y:0)); grid.addLine(to:CGPoint(x:x,y:h))
            }
            for k in 0...2 {
                let yy=y(Double(k)*scale/2)
                grid.move(to:CGPoint(x:0,y:yy)); grid.addLine(to:CGPoint(x:w,y:yy))
            }
            ctx.stroke(grid,with:.color(.white.opacity(0.10)),lineWidth:0.7)
            let guide=cache ? 0.5:target
            var line=Path()
            line.move(to:CGPoint(x:0,y:y(guide)));line.addLine(to:CGPoint(x:w,y:y(guide)))
            ctx.stroke(line,with:.color((cache ? amber:Color.white).opacity(0.45)),
                       style:StrokeStyle(lineWidth:0.8,dash:[3,4]))
            guard let end=points.last?.time else {return}
            func plot(_ color:Color,_ fill:Bool,_ dashed:Bool=false, value:(Traffic.Point)->Double?) {
                var path=Path()
                var first:CGPoint?, last:CGPoint?
                for sample in points {
                    guard let v=value(sample) else {continue}
                    let p=CGPoint(x:3+(w-6)*(1-(end-sample.time)/60),y:y(v))
                    if first==nil {path.move(to:p);first=p} else {path.addLine(to:p)}
                    last=p
                }
                guard let start=first,let tip=last else {return}
                if fill {
                    var area=path
                    area.addLine(to:CGPoint(x:tip.x,y:h))
                    area.addLine(to:CGPoint(x:start.x,y:h))
                    area.closeSubpath()
                    ctx.fill(area,with:.linearGradient(Gradient(colors:[color.opacity(0.32),color.opacity(0.04)]),
                                                     startPoint:.zero,endPoint:CGPoint(x:0,y:h)))
                }
                ctx.stroke(path,with:.color(color),style:StrokeStyle(lineWidth:1.6,lineCap:.round,lineJoin:.round,dash:dashed ? [4,3]:[]))
                ctx.fill(Path(ellipseIn:CGRect(x:tip.x-2,y:tip.y-2,width:4,height:4)),with:.color(color))
            }
            if cache {plot(amber,true){$0.buffer}}
            else {
                plot(teal,true){$0.video}
                plot(sky,false,true){$0.output}
            }
            if let cursor {
                let x=3+(w-6)*(1-(end-cursor)/60)
                ctx.fill(Path(CGRect(x:x,y:0,width:1,height:h)),with:.color(.white.opacity(0.75)))
            }
        }.background(ink.opacity(0.42)).clipShape(RoundedRectangle(cornerRadius:4))
    }
}

private struct Graphs:View {
    let traffic:Traffic
    let rate:Int
    let active:Bool
    let average:Double
    @State private var secondsBack:Int?
    private func chart(cache:Bool,scale:Double,cursor:Double?) -> some View {
        GeometryReader {geo in
            Trace(points:traffic.points,target:target,cache:cache,scale:scale,cursor:cursor)
                .onContinuousHover {phase in
                    switch phase {
                    case .active(let p):
                        let t=60*(1-(p.x-3)/max(1,geo.size.width-6))
                        let step=max(0,min(60,Int(t.rounded())))
                        if step != secondsBack {secondsBack=step}
                    case .ended: secondsBack=nil
                    }
                }
        }
    }
    private var target:Double {Double(active || !traffic.points.isEmpty ? traffic.target:rate)}
    private func legend(_ label:String,_ value:Double?,_ color:Color) -> some View {
        HStack(alignment:.firstTextBaseline,spacing:5) {
            Text(label).font(.system(size:12,weight:.semibold))
            Text(value.map{String(format:"%.1f",$0)} ?? "—")
                .font(.system(size:19,weight:.semibold,design:.monospaced))
        }.foregroundStyle(color)
    }
    var body:some View {
        let point=traffic.points.last
        let selected=traffic.reading(secondsBack:secondsBack)
        let send=traffic.sending
        let high=traffic.points.reduce(target){max($0,$1.video,$1.output ?? 0)}
        let scale=max(5,ceil(high*1.12/5)*5)
        HStack(spacing:14) {
            VStack(spacing:7) {
                HStack(spacing:12) {
                    legend(active || average==0 ? L("Video"):L("Avg"),!active && average>0 ? average:point?.video,teal)
                    if send {legend(L("Sent"),point?.output,sky)}
                    Spacer(minLength:0)
                    Text("Mbps").font(number).foregroundStyle(muted)
                }.frame(height:24)
                ZStack {
                    chart(cache:false,scale:scale,cursor:selected?.time)
                    if point==nil {
                        Text(active ? L("Measuring…"):L("Start a preview, test or stream"))
                            .font(.system(size:11)).foregroundStyle(muted)
                            .padding(.horizontal,7).padding(.vertical,3).background(ink,in:RoundedRectangle(cornerRadius:4))
                    }
                }
                HStack {
                    if let selected,let point {
                        Text(point.time==selected.time ? L("Latest"):LF("−%.0f s",point.time-selected.time))
                        Spacer()
                        Text(LF("Video %.1f",selected.video)).foregroundStyle(teal)
                        if let rate=selected.output {Text(LF("Sent %.1f",rate)).foregroundStyle(sky)}
                        Text("Mbps")
                    } else {
                        Text(L("Last 60 s"))
                        Spacer()
                        Text(LF("Target %.0f  ·  0–%.0f Mbps",target,scale))
                    }
                }.font(.system(size:11)).foregroundStyle(muted).monospacedDigit()
            }.help(L("The solid line shows H.265 video. The dashed blue line includes audio and container data written to RTMPS. The horizontal guide marks the target. The scale adjusts automatically."))
            Divider()
            VStack(spacing:7) {
                HStack {
                    Text(L("Send buffer")).font(.system(size:12,weight:.semibold))
                    Spacer()
                    Text(send ? String(format:"%.1f%%",traffic.fill*100):"—")
                        .font(.system(size:17,weight:.semibold,design:.monospaced))
                        .foregroundStyle(traffic.severe ? coral:traffic.warning ? amber:.white)
                }.frame(height:24)
                ZStack {
                    if send {
                        chart(cache:true,scale:1,cursor:selected?.time)
                    } else {
                        Trace(points:[],target:0,cache:true,scale:1,cursor:nil)
                        Text(L("Streaming only")).font(.system(size:11)).foregroundStyle(muted)
                            .padding(.horizontal,7).padding(.vertical,3).background(ink,in:RoundedRectangle(cornerRadius:4))
                    }
                }
                HStack {
                    if let pct=selected?.buffer {
                        Text(LF("Peak  %.1f%%",pct*100)).foregroundStyle(amber)
                    } else {
                        Text(send ? LF("%.1f / %.0f s",traffic.wait,traffic.seconds):L("— s"))
                        Spacer()
                        Text(send ? String(format:"%.1f / %.0f MiB",Double(traffic.pending)/1048576,Double(traffic.capacity)/1048576) : "— MiB")
                    }
                }.font(.system(size:11)).foregroundStyle(muted).monospacedDigit()
            }.frame(width:160).help(LF("Peak buffer use per interval over 60 seconds (0–100%%). The guide marks 50%%. Maximum delay is %.0f seconds.",traffic.seconds))
        }.padding(.vertical,14).frame(height:148).surface()
    }
}

// A frozen snapshot, created only by the report button. The clipboard gets
// only the listed counters and format labels, never credentials or logs.
private struct SessionReport:Identifiable {
    let id=UUID()
    let title:String
    let fields:[(String,String)]
    @MainActor init(_ c:Console) {
        let t=c.traffic
        let kind=t.sending ? L("YouTube stream"):L("Local session")
        title=kind + (c.active ? L("  ·  In progress"):L("  ·  Final"))
        var rows=[
            (L("Duration"),c.clock),
            (L("Last input"),[c.port,c.format,c.audio].filter{!$0.isEmpty}.joined(separator:"  /  ")),
            (L("Video settings"),LF("H.265 10 bit  ·  Target %d Mbps", t.target)),
            (L("Video frames"),String(c.frames)),
            (L("Avg video rate"),String(format:"%.2f Mbps",c.average)),
            (L("Peak video rate"),t.points.isEmpty ? "—":String(format:"%.2f Mbps",t.peakRate)),
            (L("Interruptions"),LF("%d", c.interruptions)),
            (L("Silence added"),LF("%.2f s",c.filled))
        ]
        if t.sending {
            rows += [
                (L("Total sent"),String(format:"%.1f MB",Double(t.totalBytes)/1e6)),
                (L("Peak delay"),LF("%.2f s",t.maxWait)),
                (L("Peak buffer"),String(format:"%.1f%%",t.peakBuffer*100))
            ]
        }
        fields=rows
    }
    var text:String {(["DNx Live  ·  "+title]+fields.map{$0.0+"  "+$0.1}).joined(separator:"\n")}
}

private struct ReportPanel:View {
    let report:SessionReport
    @State private var copied=false
    @Environment(\.dismiss) private var dismiss
    var body:some View {
        VStack(alignment:.leading,spacing:13) {
            HStack {
                Text(report.title).font(.headline)
                Spacer()
                Button {dismiss()} label:{Image(systemName:"xmark.circle.fill")}
                    .buttonStyle(.plain).foregroundStyle(muted).accessibilityLabel(L("Close"))
            }
            Divider()
            ForEach(report.fields.indices,id:\.self) { i in
                let row=report.fields[i]
                HStack {
                    Text(row.0).foregroundStyle(muted)
                    Spacer()
                    Text(row.1).monospacedDigit()
                }
            }
            Divider()
            HStack {
                Text(L("Stream key excluded")).font(.caption).foregroundStyle(muted)
                Spacer()
                Button {
                    let pasteboard=NSPasteboard.general
                    pasteboard.clearContents()
                    copied=pasteboard.setString(report.text,forType:.string)
                } label:{Label(copied ? L("Copied"):L("Copy Report"),systemImage:copied ? "checkmark":"doc.on.doc")}
            }
        }.frame(width:340).padding(18).preferredColorScheme(.dark)
    }
}

private struct Dashboard: View {
    @ObservedObject var c:Console
    @State var confirm = false
    @State var deleteKey = false
    @State private var report:SessionReport?
    private var inputIssue:Bool {!c.problem.isEmpty || c.status == .error || c.recovery != 0}
    private var issue:Bool {inputIssue || c.bufferWarning || c.filling || c.previewError}
    private var tone:Color {c.live && c.status == .streaming ? coral:issue ? amber:teal}
    private var info:String {
        if !c.problem.isEmpty {return c.problem}
        if c.status == .error {return c.notice}
        if c.bufferWarning {
            return c.traffic.severe ? L("The send buffer is almost full. Check upload speed.") :
                L("The send buffer is growing. Check upload speed and target bitrate.")
        }
        if c.recovery != 0 {return LF("Waiting up to 20 seconds for the original format (%@).", c.format)}
        if !c.notice.isEmpty {return c.notice}
        if c.filling {return L("Audio interrupted. Filling gaps with silence.")}
        if c.previewError {return L("Preview decoding failed. Check the stream status.")}
        if c.active && c.measured>Double(c.rate)*1.3 {return L("Video bitrate is over 30% above target.")}
        if c.active && c.interval>2.1 {return L("The keyframe interval is too long.")}
        if c.live {return L("Sent shows the app’s write rate. Check visibility in YouTube Studio.")}
        return c.active ? L("Local check only. Nothing is recorded or sent."):L("Preview and the 10-second test work without a stream key.")
    }
    private var header:some View {
        HStack(spacing:12) {
            Image(systemName:"antenna.radiowaves.left.and.right").font(.system(size:22,weight:.semibold))
                .foregroundStyle(teal).frame(width:42,height:42).background(teal.opacity(0.12),in:RoundedRectangle(cornerRadius:12))
            VStack(alignment:.leading,spacing:2) {
                Text("DNx Live").font(.system(size:21,weight:.bold))
                Text("YouTube Live  /  RTMPS").font(.system(size:11,weight:.medium)).foregroundStyle(muted)
            }
            Spacer()
            HStack(spacing:8) {
                Image(systemName:"cable.connector").foregroundStyle(muted)
                Text(c.device.isEmpty ? L("DNxIQ offline"):c.device).fontWeight(.medium)
                if let temp=c.signalInfo.temp {
                    Label(temp,systemImage:"thermometer.medium").font(number).foregroundStyle(muted)
                        .help(L("Board temperature reported by the DeckLink SDK"))
                }
                Button { c.scan() } label:{Label(L("Rescan"),systemImage:"arrow.clockwise")}.disabled(c.active)
            }
            Spacer()
            Button {report=SessionReport(c)} label:{Label(L("Report"),systemImage:"chart.bar.xaxis")}
                .disabled(c.frames==0)
                .help(L("View a snapshot of this session. Results stay available until the next start or rescan."))
                .popover(item:$report,arrowEdge:.bottom) {ReportPanel(report:$0)}
            HStack(spacing:7) {
                Circle().fill(tone).frame(width:8,height:8)
                Text(c.status.title).font(.system(size:13,weight:.bold))
            }.foregroundStyle(tone).padding(.horizontal,12).padding(.vertical,6)
                .background(tone.opacity(0.12),in:Capsule())
            Text(c.clock).font(.system(size:25,weight:.medium,design:.monospaced))
                .help(L("Media time elapsed in this session"))
        }.frame(height:44)
    }
    private var signalLabel:String {
        if c.device.isEmpty {return L("Offline")}
        if c.recovery==2 {return L("Mismatch")}
        if c.recovery != 0 {return L("Waiting")}
        if !c.signalInfo.locked {return c.active ? L("Checking"):L("No signal")}
        return c.active ? "LOCK":L("Detected")
    }
    private var video:some View {
        let signal=c.signalInfo
        let locked=signal.locked && c.recovery==0
        return VStack(alignment:.leading,spacing:9) {
            HStack(spacing:8) {
                Image(systemName:"video").foregroundStyle(teal)
                Text(L("Video input")).fontWeight(.semibold)
                Text(c.port).font(mono)
                Text(c.format.isEmpty || c.recovery != 0 ? "—":c.format).font(mono)
                Spacer()
                Label(signalLabel,systemImage:locked ? "checkmark.circle.fill":"exclamationmark.triangle")
                    .font(.system(size:12,weight:.semibold)).foregroundStyle(locked ? teal:amber)
                    .help(L("While idle, this shows the last detected input. Click Rescan after changing ports."))
            }
            HStack {
                Text(!locked ? L("Input details unavailable") : signal.details.isEmpty ? L("No signal details"):signal.details)
                Spacer(minLength:2)
                if locked {Text(signal.link)}
            }.font(.system(size:12)).foregroundStyle(muted).lineLimit(1).minimumScaleFactor(0.86)
                .help(L("Detected input properties may differ from the encoder settings."))
            Divider()
            HStack(spacing:8) {
                Text("H.265  ·  10 bit").font(.system(size:12,weight:.semibold))
                Spacer()
                Text(L("Target")).font(.caption).foregroundStyle(muted)
                Text("\(c.rate) Mbps").font(mono)
                Button(LF("Suggested %d", c.recommended)) { c.rate=c.recommended }.disabled(c.active)
            }
            Slider(value:Binding(get:{Double(c.rate)},set:{c.rate=Int($0.rounded())}),in:3...50)
                .tint(teal).disabled(c.active).accessibilityLabel(L("Target bitrate"))
        }.frame(height:164).surface()
    }
    private var previewBar:some View {
        HStack(spacing:12) {
            Toggle(c.previewing ? L("Show video"):L("Preview"),isOn:Binding(get:{c.previewEnabled},set:c.setPreviewEnabled))
                .toggleStyle(.switch).tint(teal).disabled(c.stopping)
                .help(L("Turn off local decoding and rendering while continuing to stream video and audio."))
            Spacer()
            Text(c.traffic.fps.map{String(format:"%.1f fps",$0)} ?? "— fps").font(number)
                .help(L("Video frames muxed per second over the past 3 seconds. Preview refreshes separately."))
            Divider().frame(height:12)
            Text(c.interval==0 ? L("Keyframe — s"):LF("Keyframe %.2f s",c.interval)).font(number)
                .foregroundStyle(c.interval>2.1 ? amber:muted).help(L("Most recent keyframe interval"))
            if c.previewing {Button(L("End Preview")){c.stop()}.disabled(c.stopping)}
        }.frame(height:32)
    }
    private func stat(_ name:String,_ value:String) -> some View {
        VStack(alignment:.leading,spacing:3){
            Text(name).font(.system(size:11)).foregroundStyle(muted)
            Text(value).font(mono)
        }.frame(maxWidth:.infinity,alignment:.leading)
    }
    private var totals:some View {
        VStack(alignment:.leading,spacing:14) {
            HStack {
                Text(c.live ? L("Stream summary"):L("Local test")).fontWeight(.semibold)
                Spacer()
                if c.live {
                    Link(destination:URL(string:"https://studio.youtube.com/")!) {
                        Label("YouTube Studio",systemImage:"arrow.up.right.square").foregroundStyle(teal)
                    }
                }
            }
            HStack {
                stat(L("Video frames"),String(c.frames))
                stat(L("Peak video"),String(format:"%.1f Mbps",c.traffic.peakRate))
                stat(L("Interruptions"),LF("%d", c.interruptions))
            }
            HStack {
                stat(L("Total sent"),c.live ? String(format:"%.1f MB",Double(c.traffic.totalBytes)/1e6):"—")
                stat(L("Peak delay"),c.live ? LF("%.2f s",c.traffic.maxWait):"—")
                stat(L("Peak buffer"),c.live ? String(format:"%.1f%%",100*c.traffic.peakBuffer):"—")
            }
        }
    }
    private var credentials:some View {
        VStack(alignment:.leading,spacing:10) {
            HStack {
                Text(L("Stream key")).fontWeight(.semibold)
                Spacer()
                Link(destination:URL(string:"https://studio.youtube.com/")!) {
                    Label("YouTube Studio",systemImage:"arrow.up.right.square").foregroundStyle(teal)
                }
            }
            HStack {
                SecureField(L("Paste RTMPS stream key"),text:$c.key).textFieldStyle(.roundedBorder).controlSize(.large)
                    .onChange(of:c.key) { _,v in c.key=v.trimmingCharacters(in:.whitespacesAndNewlines); if !v.isEmpty {c.keyMessage=""} }
                Button {c.key=""} label:{Image(systemName:"xmark.circle.fill")}.buttonStyle(.plain).help(L("Clear field"))
                Button(c.saved ? L("Update key"):L("Save on Mac")) { c.saveKey() }.disabled(!c.validKey)
                if c.saved {
                    Button(L("Delete")) {deleteKey=true}
                        .alert(L("Delete the saved stream key?"),isPresented:$deleteKey) {
                            Button(L("Cancel"),role:.cancel) {}
                            Button(L("Delete"),role:.destructive) {c.deleteKey()}
                        }
                }
            }.disabled(c.active && !c.previewing)
            Text(!c.key.isEmpty && !c.validKey ? L("Enter only the stream key. Omit the URL.") :
                    [c.keyMessage, L("Saved keys are plain text in a file restricted to your Mac account.")].filter { !$0.isEmpty }.joined(separator:" "))
                .font(.caption).foregroundStyle(!c.key.isEmpty && !c.validKey ? Color.orange:muted)
                .frame(height:29,alignment:.topLeading)
        }
    }
    private var actions:some View {
        HStack(spacing:10) {
            if c.active && !c.previewing {
                Button { c.stop() } label: {
                    Label(c.test ? L("Cancel Test"):L("Stop Streaming"),systemImage:"stop.fill").frame(maxWidth:.infinity)
                }.buttonStyle(.borderedProminent).tint(coral).disabled(c.stopping)
            } else {
                if !c.previewing {
                    Button { c.start(local:true) } label: {
                        Label(L("10-Second Test"),systemImage:"waveform")
                    }.disabled(!c.ready)
                }
                Button {confirm=true} label: {
                    Label(L("Stream to YouTube…"),systemImage:"antenna.radiowaves.left.and.right").frame(maxWidth:.infinity)
                }.buttonStyle(.borderedProminent).tint(Color(red:0.83,green:0.18,blue:0.20))
                    .disabled((!c.ready && !c.previewing) || c.stopping || !c.validKey || c.recovery != 0)
            }
        }.controlSize(.large)
    }
    var body:some View {
        VStack(spacing:14) {
            header
            HStack(alignment:.top,spacing:16) {
                VStack(spacing:10) {
                    PreviewScreen(c:c,image:c.image)
                    previewBar
                    Graphs(traffic:c.traffic,rate:c.rate,active:c.active,average:c.measured)
                }.frame(width:512)
                VStack(spacing:12) {
                    video
                    Stereo(display:c.meters,source:c.audio,filling:c.filling,gap:c.filled,monitoring:c.active)
                    Group {
                        if c.active && !c.previewing {totals}
                        else {credentials}
                    }.frame(maxWidth:.infinity,alignment:.leading).frame(height:164).surface()
                }.frame(width:422)
            }
            HStack(spacing:16) {
                let warn=issue || (c.active && (c.measured>Double(c.rate)*1.3 || c.interval>2.1))
                HStack(spacing:8) {
                    Image(systemName:warn ? "exclamationmark.triangle.fill":"info.circle")
                    Text(info).font(.system(size:12)).fixedSize(horizontal:false,vertical:true)
                }.frame(width:512,alignment:.leading).foregroundStyle(warn ? amber:muted)
                actions.frame(width:422)
            }.frame(height:42)
        }.padding(.horizontal,20).padding(.vertical,16).background(ink)
        .preferredColorScheme(.dark)
        .alert(L("Send video and audio to YouTube?"),isPresented:$confirm) {
            Button(L("Cancel"),role:.cancel) {}
            Button(L("Start Streaming"),role:.destructive) { c.confirmedLive() }
        } message: {
            Text(LF("%@  %@  ·  H.265 10 bit  ·  %d Mbps  ·  Stereo\nAuto-start may make your stream public immediately. Check visibility in YouTube Studio.", c.port, c.format, c.rate))
        }
    }
}


@MainActor final class AppDelegate:NSObject, NSApplicationDelegate, NSWindowDelegate {
    private var window:NSWindow!
    private let console=Console()
    func applicationDidFinishLaunching(_ notification: Notification) {
        NSApp.setActivationPolicy(.regular)
        console.scan()
        if !CommandLine.arguments.contains("--render-ui") {
            console.loadKey()
        }
        let view=NSHostingView(rootView:Dashboard(c:console))
        window=NSWindow(contentRect:NSRect(origin:.zero,size:view.fittingSize),styleMask:[.titled,.closable,.miniaturizable],backing:.buffered,defer:false)
        window.title="DNx Live"
        window.appearance=NSAppearance(named:.darkAqua)
        window.contentView=view
        window.delegate=self
        window.center()
        window.makeKeyAndOrderFront(nil)
        NSApp.activate(ignoringOtherApps:true)
        updateVisibility()
        if CommandLine.arguments.contains("--render-ui") {
            DispatchQueue.main.asyncAfter(deadline:.now()+0.7) {
                if let rep=view.bitmapImageRepForCachingDisplay(in:view.bounds) {
                    view.cacheDisplay(in:view.bounds,to:rep)
                    try? rep.representation(using:.png,properties:[:])?.write(to:URL(fileURLWithPath:".build/ui.png"))
                }
                NSApp.terminate(nil)
            }
        }
    }
    private func updateVisibility() {
        guard let window else {return}
        console.setWindowVisible(!NSApp.isHidden && window.isVisible && !window.isMiniaturized
                                 && window.occlusionState.contains(.visible))
    }
    func windowDidChangeOcclusionState(_ notification:Notification) {updateVisibility()}
    func windowDidMiniaturize(_ notification:Notification) {console.setWindowVisible(false)}
    func windowDidDeminiaturize(_ notification:Notification) {updateVisibility()}
    func applicationDidHide(_ notification:Notification) {console.setWindowVisible(false)}
    func applicationDidUnhide(_ notification:Notification) {updateVisibility()}
    func applicationShouldTerminateAfterLastWindowClosed(_ sender:NSApplication)->Bool {true}
    func applicationWillTerminate(_ notification:Notification) {console.close()}
    func windowShouldClose(_ sender:NSWindow)->Bool { confirmQuit() }
    func applicationShouldTerminate(_ sender:NSApplication)->NSApplication.TerminateReply {
        confirmQuit() ? .terminateNow:.terminateCancel
    }
    func confirmQuit()->Bool {
        if console.active && !console.test {
            let alert=NSAlert()
            alert.messageText=L("Stop streaming and quit?")
            alert.addButton(withTitle:L("Cancel"))
            alert.addButton(withTitle:L("Stop and Quit"))
            if alert.runModal() != .alertSecondButtonReturn {return false}
            console.close()
        }
        return true
    }
}

@main struct LiveApp {
    @MainActor static func main() {
        signal(SIGPIPE,SIG_IGN)
        let app=NSApplication.shared
        let delegate=AppDelegate()
        app.delegate=delegate
        let main=NSMenu()
        for (title,items) in [("DNx Live",[(L("About DNx Live"),"orderFrontStandardAboutPanel:",""),(L("Hide DNx Live"),"hide:","h"),(L("Quit DNx Live"),"terminate:","q")]),
            (L("Window"),[(L("Minimize"),"performMiniaturize:","m")]),
            (L("Edit"),[(L("Cut"),"cut:","x"),(L("Copy"),"copy:","c"),(L("Paste"),"paste:","v"),(L("Select All"),"selectAll:","a")])] {
            let sub=NSMenu(title:title)
            for (name,action,key) in items { sub.addItem(withTitle:name,action:Selector(action),keyEquivalent:key) }
            let item=NSMenuItem()
            item.submenu=sub
            main.addItem(item)
        }
        app.mainMenu=main
        withExtendedLifetime(delegate){app.run()}
    }
}
