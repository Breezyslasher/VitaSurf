/*
 * Parse documents and fragments with libdom and hubbub and print each tree
 * as the html5lib tests write them, for tree-construction.py.
 *
 * In: "<scripting 0|1> <context element, or -> <length>\n" and the markup,
 * over and over; out: the tree and a form feed for each. With an argument
 * the markup is given to the parser that many bytes at a time.
 *
 *   gcc -w tree-dump.c -o tree-dump \
 *       $(pkg-config --cflags --libs --static libdom libhubbub libparserutils libwapcaplet)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dom/dom.h>
#include <dom/bindings/hubbub/parser.h>
static void msg(uint32_t s, void *c, const char *m, ...){}
static dom_hubbub_error scr(void *c, dom_node *n){return DOM_HUBBUB_OK;}
static void ind(int d){printf("| ");for(int i=0;i<d;i++)printf("  ");}
static void put(dom_string*s){if(s)fwrite(dom_string_data(s),1,dom_string_byte_length(s),stdout);}
static int cmp(const void*a,const void*b){return strcmp(*(char**)a,*(char**)b);}
static const char*nsp(dom_node*n){dom_string*ns=NULL;const char*r="";dom_node_get_namespace(n,&ns);if(ns){if(strstr(dom_string_data(ns),"svg"))r="svg ";else if(strstr(dom_string_data(ns),"MathML"))r="math ";dom_string_unref(ns);}return r;}
static void walk(dom_node*n,int d){
 dom_node_type t;dom_node_get_node_type(n,&t);dom_string*nm=NULL,*v=NULL;
 if(t==DOM_ELEMENT_NODE){
  dom_node_get_node_name(n,&nm);
  const char*p=nsp(n);
  ind(d);printf("<%s",p);
  if(*p)put(nm);else for(size_t i=0;i<dom_string_byte_length(nm);i++){char c=dom_string_data(nm)[i];putchar(c>='A'&&c<='Z'?c+32:c);}
  int tpl=!strcasecmp(dom_string_data(nm),"template")&&!*p;
  printf(">\n");
  dom_namednodemap*a=NULL;dom_node_get_attributes(n,&a);dom_ulong l=0;if(a)dom_namednodemap_get_length(a,&l);
  char**v2=calloc(l+1,sizeof(char*));
  for(dom_ulong i=0;i<l;i++){dom_node*at;dom_namednodemap_item(a,i,&at);dom_string*an,*av;dom_node_get_node_name(at,&an);dom_node_get_node_value(at,&av);
   const char*x=dom_string_data(an);char b[4096];snprintf(b,4096,"%s",x);
   if(*p&&(!strncmp(b,"xlink:",6)||!strcmp(b,"xml:lang")||!strcmp(b,"xml:space")||!strncmp(b,"xmlns:",6)))*strchr(b,':')=' ';
   size_t z=strlen(b)+(av?dom_string_byte_length(av):0)+8;v2[i]=malloc(z);snprintf(v2[i],z,"%s=\"%s\"",b,av?dom_string_data(av):"");
   dom_string_unref(an);if(av)dom_string_unref(av);dom_node_unref(at);}
  qsort(v2,l,sizeof(char*),cmp);
  for(dom_ulong i=0;i<l;i++){ind(d+1);printf("%s\n",v2[i]);free(v2[i]);}free(v2);
  if(a)dom_namednodemap_unref(a);
  if(tpl){ind(d+1);printf("content\n");d++;}
 }else if(t==DOM_TEXT_NODE||t==DOM_CDATA_SECTION_NODE){dom_node_get_node_value(n,&v);ind(d);putchar('"');put(v);printf("\"\n");}
 else if(t==DOM_COMMENT_NODE){dom_node_get_node_value(n,&v);ind(d);printf("<!-- ");put(v);printf(" -->\n");}
 else if(t==DOM_DOCUMENT_TYPE_NODE){dom_string*p=NULL,*s=NULL;dom_document_type_get_name((dom_document_type*)n,&nm);dom_document_type_get_public_id((dom_document_type*)n,&p);dom_document_type_get_system_id((dom_document_type*)n,&s);
  ind(d);printf("<!DOCTYPE ");put(nm);if((p&&dom_string_byte_length(p))||(s&&dom_string_byte_length(s))){printf(" \"");put(p);printf("\" \"");put(s);printf("\"");}printf(">\n");}
 if(nm)dom_string_unref(nm);if(v)dom_string_unref(v);
 dom_node*c=NULL,*x;dom_node_get_first_child(n,&c);while(c){walk(c,t==DOM_DOCUMENT_NODE?d:d+1);dom_node_get_next_sibling(c,&x);dom_node_unref(c);c=x;}
}
int main(int argc,char**argv){int on;unsigned len;int chunk=argc>1?atoi(argv[1]):0;
 char ctx[64];while(scanf("%d %63s %u",&on,ctx,&len)==3){getchar();char*b=malloc(len+1);if(fread(b,1,len,stdin)!=len)return 1;
  dom_hubbub_parser_params p={0};p.enc="UTF-8";p.fix_enc=true;p.enable_script=on;p.msg=msg;p.script=scr;
  dom_hubbub_parser*ps;dom_document*doc;dom_document_fragment*fr=NULL;
  if(strcmp(ctx,"-")){char*n=ctx;p.context_ns='h';if(!strncmp(n,"svg:",4)){p.context_ns='s';n+=4;}else if(!strncmp(n,"math:",5)){p.context_ns='m';n+=5;}p.context=n;
   if(dom_implementation_create_document(DOM_IMPLEMENTATION_HTML,NULL,NULL,NULL,NULL,NULL,&doc))return 3;
   if(dom_hubbub_fragment_parser_create(&p,doc,&ps,&fr)!=DOM_HUBBUB_OK)return 2;}
  else if(dom_hubbub_parser_create(&p,&ps,&doc)!=DOM_HUBBUB_OK)return 2;
  if(chunk){for(unsigned i=0;i<len;i+=chunk)dom_hubbub_parser_parse_chunk(ps,(uint8_t*)b+i,len-i<chunk?len-i:chunk);}
  else if(len)dom_hubbub_parser_parse_chunk(ps,(uint8_t*)b,len);
  dom_hubbub_parser_completed(ps);dom_hubbub_parser_destroy(ps);
  if(fr){dom_node*r=NULL,*c=NULL,*x;dom_node_get_first_child(fr,&r);if(r){dom_node_get_first_child(r,&c);while(c){walk(c,0);dom_node_get_next_sibling(c,&x);dom_node_unref(c);c=x;}dom_node_unref(r);}dom_node_unref(fr);}else walk((dom_node*)doc,0);printf("\f\n");fflush(stdout);dom_node_unref(doc);free(b);}
 return 0;}
