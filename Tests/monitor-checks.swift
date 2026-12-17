import Foundation

@main struct TestMonitor {
    static func main() {
        let cap:Int64=96 << 20
        var t=Traffic(capacity:cap,seconds:15,rate:35,sending:true)
        precondition(!t.update(at:0,frames:0,bytes:0,sent:0,queued:0,age:0))
        precondition(!t.update(at:1,frames:1,bytes:100,sent:100,queued:0,age:0))
        precondition(!t.update(at:1.5,frames:31,bytes:100,sent:100,queued:cap/2,age:0.1))
        precondition(t.warning && !t.severe)
        precondition(t.update(at:2,frames:61,bytes:5625100,sent:4375100,queued:0,age:0))
        let p=t.points[0]
        precondition(!t.warning && p.video==45 && p.output==35 && p.buffer==0.5 && t.fill==0)
        precondition(t.update(at:4,frames:181,bytes:5625100,sent:4375100,queued:200,age:2))
        precondition(t.fps==60 && t.warning && !t.severe && t.points.last!.output==0)
        precondition(t.reading(secondsBack:2)?.video==45 && t.reading(secondsBack:10)==nil)
        t.update(at:4.5,frames:181,bytes:5625100,sent:4375100,queued:1,age:12)
        precondition(t.severe)
        for i in 5...5000 {
            t.update(at:Double(i),frames:Int64(i)*60,bytes:5625100,sent:4375100,queued:0,age:0)
        }
        precondition(t.points.count==61 && t.fps==60 && t.peakRate==45 && t.maxWait==12 && t.peakBuffer==0.5)
        precondition(t.reading(secondsBack:60)?.time==4940 && t.reading(secondsBack:61)==nil)
        var local=Traffic(capacity:cap,seconds:15,rate:10)
        for i in 1...3 {
            local.update(at:Double(i),frames:Int64(i)*30,bytes:Int64(i)*1250000,sent:10,queued:cap,age:16)
        }
        precondition(local.points.count==2 && !local.warning && local.totalBytes==0)
        precondition(local.points[0].output==nil && local.points[0].buffer==nil && local.fps==30)
        print("PASS: 60s history / hover / peaks / 45 vs 35 Mbps / stall / time and size warnings / offline")
        var a=AudioLevels()
        func sound(_ at:Double,_ peak:Int32) {a.update(time:at,l:0,r:0,lPeak:peak,rPeak:0)}
        sound(0,32767);sound(1.99,0)
        precondition(a.atLimit && !a.quiet && a.right.held==0)
        sound(2.01,0)
        precondition(!a.atLimit && !a.quiet)
        sound(12,0)
        precondition(a.quiet)
        sound(13,16384)
        precondition(!a.quiet && abs(ChannelPeak.db(a.left.held)+6.0206)<0.001)
        precondition(ChannelPeak.fraction(1)==1 && ChannelPeak.fraction(0)==0)
        print("PASS: peak hold / near-silence / dBFS / separate channels")
    }
}
