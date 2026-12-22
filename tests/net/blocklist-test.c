#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "vita/platform/vita_blocklist.h"
int main(void){
  struct { const char*h; bool want; } t[] = {
    {"doubleclick.net",1},{"stats.g.doubleclick.net",1},{"adoubleclick.net",0},
    {"notdoubleclick.net",0},{"doubleclick.net.evil.com",0},
    {"www.bbc.com",0},{"scripts.webcontentassessor.com",1},
    {"client.px-cloud.net",1},{"px-cloud.net",0+1},{"google-analytics.com",1},
    {"www.google.com",0},{"recaptcha.net",0},{"googlevideo.com",0},
    {"fonts.googleapis.com",0},{"GOOGLE-ANALYTICS.COM",1},
    {"a.nr-data.net",1},{"segment.io",1},{"mysegment.io",0},
    {"",0},{"net",0},{".net",0},
  };
  int bad=0,n=sizeof(t)/sizeof(t[0]);
  for(int i=0;i<n;i++){bool g=vita_host_blocked(t[i].h);if(g!=t[i].want){printf("FAIL %s got %d want %d\n",t[i].h,g,t[i].want);bad++;}}
  printf("%d cases, %d bad; list has %d hosts\n",n,bad,(int)(sizeof(vita_blocked_hosts)/sizeof(vita_blocked_hosts[0])));
  return bad!=0;
}
