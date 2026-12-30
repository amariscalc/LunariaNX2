/* A bounded tree owned by one Activity. Indices start at one, zero is null. */
static unsigned view_index(const GuestWindow *w,dvm_ref ref)
{
    if (w && ref) for (unsigned i=1;i<=w->count;i++) if (w->nodes[i].ref==ref) return i;
    return 0;
}
static dvm_ref view_find(const GuestWindow *w,unsigned idx,int id)
{
    if (!idx || id<0) return 0;
    const GuestView *v=&w->nodes[idx];
    if (v->id==id) return v->ref;
    for (unsigned i=v->first;i;i=w->nodes[i].next) {
        dvm_ref ref=view_find(w,i,id);
        if (ref) return ref;
    }
    return 0;
}
static bool android_views(struct startup_trace *t,struct dvm *vm,const char *cls,
    const char *method,const char *sig,dvm_ref self,const union dvm_value *a,int nargs,
    union dvm_value *out)
{
    if (!self || !t->activity || !t->created) return false;
#define IS(name,signature,count) (nargs==(count) && !strcmp(method,name) && !strcmp(sig,signature))
    GuestWindow *w=t->window;
    if (self==t->activity) {
        if (!strcmp(cls,"android/app/Activity") && IS("<init>","()V",0)) {
            if (t->activity_initialized) return false;
            t->activity_initialized=true;
            dvm_pin(vm,self);
            return true;
        }
        if (!t->activity_initialized) return false;
        if (!strcmp(cls,"android/app/Activity") && IS("onCreate","(Landroid/os/Bundle;)V",1)) {
            if (!t->activity_called || t->activity_super) return false;
            t->activity_super=true;
            return true;
        }
        if (IS("getApplication","()Landroid/app/Application;",0)) {out->l=t->application;return true;}
        if (IS("setContentView","(Landroid/view/View;)V",1)) {
            unsigned idx=view_index(w,a[0].l);
            if (!idx || w->nodes[idx].parent) return false;
            w->root=idx;return true;
        }
        if (IS("findViewById","(I)Landroid/view/View;",1)) {
            out->l=w?view_find(w,w->root,a[0].i):0;return true;
        }
        return false;
    }
    unsigned idx=view_index(w,self);
    if (IS("<init>","(Landroid/content/Context;)V",1)) {
        const char *names[]={"android/view/View","android/widget/FrameLayout",
                             "android/widget/LinearLayout","android/widget/TextView"};
        unsigned kind=0;
        while (kind<4 && strcmp(cls,names[kind])) kind++;
        if (kind==4 || idx || !a[0].l || (a[0].l!=t->activity && a[0].l!=t->application &&
            a[0].l!=t->base)) return false;
        if (!w) w=t->window=calloc(1,sizeof *w);
        if (!w || w->count>=VIEW_LIMIT) return false;
        w->nodes[++w->count]=(GuestView){.ref=self,.kind=(ViewKind)kind,.context=a[0].l,
            .width=-1,.height=-1,.id=-1,.foreground=0xffffffff};
        dvm_pin(vm,self);
        return true;
    }
    if (!idx) return false;
    GuestView *v=&w->nodes[idx];
    if (IS("getContext","()Landroid/content/Context;",0)) {out->l=v->context;return true;}
    if (IS("setId","(I)V",1)) {v->id=a[0].i;return true;}
    if (IS("getId","()I",0)) {out->i=v->id;return true;}
    if (IS("findViewById","(I)Landroid/view/View;",1)) {out->l=view_find(w,idx,a[0].i);return true;}
    if (IS("setBackgroundColor","(I)V",1)) {v->background=(uint32_t)a[0].i;return true;}
    if (IS("setPadding","(IIII)V",4)) {
        for (int i=0;i<4;i++) if (a[i].i<0 || a[i].i>32767) return false;
        for (int i=0;i<4;i++) v->pad[i]=a[i].i;
        return true;
    }
    if (IS("getVisibility","()I",0)) {out->i=v->visibility;return true;}
    if (IS("setVisibility","(I)V",1)) {
        if (a[0].i!=0 && a[0].i!=4 && a[0].i!=8) return false;
        v->visibility=a[0].i;return true;
    }
    if (v->kind==TEXT_VIEW) {
        if (IS("setTextColor","(I)V",1)) {v->foreground=a[0].i;return true;}
        if (IS("setText","(Ljava/lang/CharSequence;)V",1)) {
            const char *text=a[0].l?dvm_string_utf8(vm,a[0].l):"";
            if (!text || strlen(text)>=sizeof v->text) return false;
            if (a[0].l) dvm_pin(vm,a[0].l);
            if (v->text_ref) dvm_unpin(vm,v->text_ref);
            strcpy(v->text,text);v->text_ref=a[0].l;return true;
        }
        if (IS("getText","()Ljava/lang/CharSequence;",0)) {
            out->l=v->text_ref?v->text_ref:dvm_new_string(vm,"");return out->l!=0;
        }
    }
    if (v->kind==LINEAR_LAYOUT && IS("setOrientation","(I)V",1)) {
        if (a[0].i!=0 && a[0].i!=1) return false;
        v->vertical=a[0].i;return true;
    }
    if (v->kind!=FRAME_LAYOUT && v->kind!=LINEAR_LAYOUT) return false;
    if (IS("addView","(Landroid/view/View;)V",1) || IS("addView","(Landroid/view/View;II)V",3)) {
        unsigned child=view_index(w,a[0].l);
        if (!child || w->root==child || w->nodes[child].parent) return false;
        for (unsigned i=idx;i;i=w->nodes[i].parent) if (i==child) return false;
        if (nargs==3) {
            for (int i=1;i<=2;i++) if (a[i].i< -1 || a[i].i>32767) return false;
            w->nodes[child].width=a[1].i;w->nodes[child].height=a[2].i;
        }
        if (v->last) w->nodes[v->last].next=child;else v->first=child;
        w->nodes[child].parent=idx;v->last=child;return true;
    }
    if (IS("getChildCount","()I",0)) {
        out->i=0;
        for (unsigned i=v->first;i;i=w->nodes[i].next) out->i++;
        return true;
    }
    if (IS("getChildAt","(I)Landroid/view/View;",1)) {
        int n=a[0].i;
        unsigned i=v->first;
        while (i && n>0) {i=w->nodes[i].next;n--;}
        out->l=n==0?w->nodes[i].ref:0;return true;
    }
#undef IS
    return false;
}

static bool submit_activity(struct startup_trace *t,PresentFrame show,void *context)
{
    GuestWindow *w=t->window;
    bool drawn=false,shown=false;
    if (t->created && t->activity_created && t->activity_super && !t->external_calls && w && w->root) {
        size_t stride=4*WINDOW_WIDTH;
        uint8_t *frame=malloc(stride*WINDOW_HEIGHT);
        drawn=window_draw(w,frame,WINDOW_WIDTH,WINDOW_HEIGHT,stride);
        if (drawn && show) shown=show(frame,WINDOW_WIDTH,WINDOW_HEIGHT,context);
        free(frame);
    }
    if (t->log) fprintf(t->log,"window_views=%u\nwindow_content=%s\nwindow_rendered=%s\nwindow_presented=%s\n",
        w?w->count:0,w && w->root?"yes":"no",drawn?"yes":"no",shown?"yes":"no");
    return shown;
}
