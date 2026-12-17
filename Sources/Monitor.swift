import Foundation

// One sample per second of monotonic wall time. No pictures, audio buffers,
// keys or network addresses are stored. Missing measurements are not zeroes.
struct Traffic {
    struct Point {
        let time: Double
        let video: Double
        let output: Double?
        let buffer: Double?
        let frames: Int64
    }
    private struct Counts {
        let time: Double
        let frames, bytes, sent: Int64
    }
    private var last:Counts?
    private(set) var points:[Point] = []
    private(set) var fps:Double?
    private(set) var peakRate=0.0
    private(set) var maxWait=0.0
    private(set) var peakBuffer=0.0
    private(set) var totalBytes:Int64=0
    private(set) var wait=0.0
    private(set) var pending:Int64=0
    private(set) var target=0
    private(set) var sending=false
    private var bucketHigh=0.0
    let capacity:Int64
    let seconds:Double

    init(capacity:Int64, seconds:Double, rate:Int=0, sending:Bool=false) {
        self.capacity=max(1,capacity)
        self.seconds=max(1,seconds)
        self.target=rate
        self.sending=sending
    }

    var fill:Double {min(1,Double(pending)/Double(capacity))}
    var warning:Bool {sending && (wait>=2 || fill>=0.5)}
    var severe:Bool {sending && (wait>=seconds*0.8 || fill>=0.8)}

    func reading(secondsBack:Int?) -> Point? {
        guard let secondsBack, let latest=points.last, (0...60).contains(secondsBack) else {return nil}
        let t=latest.time-Double(secondsBack)
        guard let nearest=points.min(by:{abs($0.time-t)<abs($1.time-t)}),
              abs(nearest.time-t)<1 else {return nil}
        return nearest
    }

    // Buffer fill is the maximum OBSERVED in the sampling window. Keep the
    // current pending bytes and age separately from this historical value.
    @discardableResult mutating func update(at time:Double, frames:Int64, bytes:Int64, sent:Int64,
                                           queued:Int64, age:Double, ending:Bool=false) -> Bool {
        if sending {
            pending=max(0,queued)
            wait=max(0,age)
            totalBytes=sent
            maxWait=max(maxWait,wait)
            peakBuffer=max(peakBuffer,fill)
            bucketHigh=max(bucketHigh,fill)
        }
        let counts=Counts(time:time,frames:frames,bytes:bytes,sent:sent)
        guard let old=last else {
            if frames>0 {last=counts}
            return false
        }
        let delta=time-old.time
        guard delta >= (ending ? 0.5:1.0) else {return false}
        last=counts
        let scale=8e-6/delta
        let video=Double(max(0,bytes-old.bytes))*scale
        let point=Point(time:time,video:video,output:sending ? Double(max(0,sent-old.sent))*scale:nil,
                        buffer:sending ? bucketHigh:nil,frames:frames)
        bucketHigh=0
        peakRate=max(peakRate,video)
        // Smooth frame-count quantisation across approximately three seconds.
        let base=points.suffix(3).first
        fps=Double(max(0,frames-(base?.frames ?? old.frames)))/(time-(base?.time ?? old.time))
        points.removeAll { $0.time < time-60 }
        points.append(point)
        return true
    }
}

struct ChannelPeak:Equatable {
    private(set) var level=0.0
    private(set) var held=0.0
    private var expires=0.0
    mutating func update(_ current:Double, peak:Int32, at time:Double) {
        level=min(1,max(current,Double(peak)/32768))
        if level==0 && held==0 {return}
        if level>=held || time>=expires {held=level; expires=time+2}
    }
    var atLimit:Bool {held>=32767.0/32768}
    static func db(_ a:Double) -> Double {20*log10(max(a,1e-6))}
    static func fraction(_ a:Double) -> Double {min(1,max(0,(db(a)+60)/60))}
}

struct AudioLevels:Equatable {
    var left=ChannelPeak(), right=ChannelPeak()
    private var quietSince:Double?
    private(set) var quiet=false
    var atLimit:Bool {left.atLimit || right.atLimit}
    mutating func update(time:Double, l:Double, r:Double, lPeak:Int32, rPeak:Int32) {
        left.update(l,peak:lPeak,at:time)
        right.update(r,peak:rPeak,at:time)
        if max(left.level,right.level)<0.001 {
            if quietSince==nil {quietSince=time}
        } else {quietSince=nil}
        quiet=quietSince.map{time-$0>=10} ?? false
    }
}
