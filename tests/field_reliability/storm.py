from pathlib import Path
import sys,subprocess
d=Path(__file__).resolve().parent
namespace={'__file__':str(d/'soak.py')}
exec((d/'soak.py').read_text().split("exe=build('soak'")[0],namespace)
code=namespace['code'].replace('unsigned r=sec%86400;', '''unsigned day=sec/86400;
     uint32_t v=(day+original*337U)*2654435761U;
     unsigned r=(sec%86400+(v>>16))%86400;''').replace('r<150','r<30+v%2800').replace('r<5570','r<5500+((v>>12)%700)').replace('r<1260','r<1200+((v>>9)%360)').replace('sec%86400>300','(sec%43200)>600').replace('rnd()%100>2','rnd()%100>8').replace('t+=200+rnd()%550;', '''if(mixed && tick%4999U==1) t+=3000;
   t+=150+rnd()%400;''')
exe=namespace['build']('storm',code)
for i,interval in enumerate([5,10,10,10,10,15,60,3600]):
 subprocess.run([str(exe),str(22101+i+int(sys.argv[3] if len(sys.argv)>3 else 0)),str(interval),"1"],check=True)
