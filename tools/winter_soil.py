"""Winter demo profile. All values are explicitly synthetic."""
from math import cos,pi
from random import Random
def smooth(t,period,seed):
    k=int(t//period)
    x=t/period-k
    a=Random(k*37+seed).uniform(-1,1)
    b=Random((k+1)*37+seed).uniform(-1,1)
    return a+(b-a)*x*x*(3-2*x)
def winter(t):
    hour=(t/3600+8)%24
    temp=5.6+1.35*cos(2*pi*(hour-17)/24)+.035*smooth(t,240,1)
    moisture=29.8-.12*(temp-5.6)+.12*smooth(t,520,2)+.035*smooth(t,75,3)
    ph=6.68+.018*smooth(t,760,4)+.006*smooth(t,110,5)
    ec=732+7*(temp-5.6)+9*(moisture-29.8)+3*smooth(t,180,6)+1.1*smooth(t,28,7)
    return dict(simulated=True,temperature_c=round(temp,1),moisture_pct=round(moisture,1),ph=round(ph,2),ec_us_cm=round(ec))
