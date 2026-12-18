/* SPDX-License-Identifier: Unlicense */
#include "vibesolaris.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x); return 1; } } while (0)

int main(void)
{
    static VSContext ctx;
    VSWorkflow w;
    VSTaskRecord t[3];
    memset(t,0,sizeof(t));
    t[0].id=1;strcpy(t[0].title,"Inspect the project");
    t[1].id=2;t[1].parent_id=1;strcpy(t[1].title,"Review the agent loop");
    t[2].id=3;t[2].parent_id=1;t[2].dependency_count=1;t[2].dependencies[0]=2;strcpy(t[2].title,"Add the approval gate");
    vs_workflow_init(&ctx.workflow);
    CHECK(!vs_workflow_matches_plan_consent(&ctx,"ok"));
    CHECK(!strcmp(vs_workflow_shadow_route(&ctx,"Run the tests, don't fix anything"),"route=verify reason=verification-prefix"));
    CHECK(vs_workflow_set_plan(&ctx.workflow,"Test typed consent",t,3)==0);
    ctx.workflow.mode=VS_MODE_MANUAL;
    CHECK(vs_workflow_matches_plan_consent(&ctx," \tOK\n"));
    CHECK(!vs_workflow_matches_plan_consent(&ctx,"ok."));
    CHECK(!vs_workflow_matches_plan_consent(&ctx,"okay"));
    CHECK(!vs_workflow_matches_plan_consent(&ctx,"ok, but change the plan"));
    CHECK(!strcmp(vs_workflow_shadow_route(&ctx,"ok"),"route=resume reason=plan-consent-shaped"));
    CHECK(!strcmp(vs_workflow_shadow_route(&ctx,"review the plan"),"route=unknown reason=plan-review-pending"));
    CHECK(!vs_workflow_authorized(&ctx.workflow)&&!ctx.workflow.action_approved);
    ctx.pending_question=1;
    CHECK(!vs_workflow_matches_plan_consent(&ctx,"ok"));
    CHECK(!strcmp(vs_workflow_shadow_route(&ctx,"ok"),"route=answer reason=pending-question"));
    ctx.pending_question=0;
    ctx.attachment_count=1;
    CHECK(!vs_workflow_matches_plan_consent(&ctx,"ok"));
    ctx.attachment_count=0;
    ctx.subagent_depth=1;
    CHECK(!vs_workflow_matches_plan_consent(&ctx,"ok"));
    ctx.subagent_depth=0;
    ctx.pending_task_valid=1;
    ctx.pending_task_revision=ctx.workflow.revision+1;
    CHECK(!vs_workflow_matches_plan_consent(&ctx,"ok"));
    ctx.pending_task_revision=ctx.workflow.revision;
    CHECK(vs_workflow_matches_plan_consent(&ctx,"ok"));
    CHECK(vs_workflow_accept(&ctx.workflow)==0);
    CHECK(!vs_workflow_matches_plan_consent(&ctx,"ok"));
    CHECK(vs_workflow_needs_action_approval(&ctx.workflow));
    ctx.workflow.phase=VS_WORKFLOW_AWAITING_ACTION;
    CHECK(!strcmp(vs_workflow_shadow_route(&ctx,"ok"),"route=unknown reason=manual-action-pending"));
    CHECK(!ctx.workflow.action_approved);

    vs_workflow_init(&w);
    CHECK(w.mode==VS_MODE_PLAN&&w.phase==VS_WORKFLOW_IDLE);
    CHECK(!strcmp(vs_workflow_mode_name(VS_MODE_AUTO),"Auto"));
    CHECK(vs_workflow_cycle_mode(&w)==VS_MODE_AUTO&&w.mode==VS_MODE_AUTO);
    CHECK(vs_workflow_cycle_mode(&w)==VS_MODE_PLAN&&w.mode==VS_MODE_PLAN);
    CHECK(vs_workflow_set_plan(&w,"Implement safe workflow",t,3)==0);
    CHECK(w.phase==VS_WORKFLOW_AWAITING_ACCEPT&&!vs_workflow_authorized(&w));
    CHECK(vs_workflow_accept(&w)==0&&vs_workflow_authorized(&w));
    CHECK(vs_workflow_task_ready(&w,1));
    CHECK(vs_workflow_task_ready(&w,2)); /* parent is a visual grouping, dependencies gate execution */
    CHECK(vs_workflow_set_task_status(&w,3,VS_TASK_FAILED,"retry") == 0);
    CHECK(!vs_workflow_task_ready(&w,3)); /* failed tasks still require completed dependencies */
    CHECK(vs_workflow_set_task_status(&w,2,VS_TASK_FAILED,"retry") == 0);
    CHECK(vs_workflow_task_ready(&w,2));
    CHECK(vs_workflow_set_task_status(&w,2,VS_TASK_COMPLETED,"child done")==0);
    CHECK(!vs_workflow_task_ready(&w,2));
    CHECK(vs_workflow_task_ready(&w,3));
    CHECK(vs_workflow_set_task_status(&w,3,VS_TASK_BLOCKED,"waiting")==0);
    CHECK(!vs_workflow_task_ready(&w,3));
    t[2].dependencies[0]=99;
    CHECK(vs_workflow_set_plan(&w,"Invalid dependency",t,3)!=0);
    CHECK(vs_workflow_authorized(&w)); /* invalid proposal must not overwrite accepted plan */
    t[2].dependencies[0]=2;
    CHECK(vs_workflow_set_plan(&w,"Revised plan",t,3)==0);
    CHECK(!vs_workflow_authorized(&w)&&w.phase==VS_WORKFLOW_AWAITING_ACCEPT);
    CHECK(vs_workflow_accept(&w)==0&&vs_workflow_authorized(&w));
    /* An identical re-proposal of the accepted plan is a no-op: it must not
       reset task progress or demand re-acceptance. */
    CHECK(vs_workflow_set_task_status(&w,1,VS_TASK_COMPLETED,"done")==0);
    CHECK(vs_workflow_set_plan(&w,"Revised plan",t,3)==1);
    CHECK(vs_workflow_authorized(&w)&&w.phase==VS_WORKFLOW_DOING);
    CHECK(w.tasks[0].status==VS_TASK_COMPLETED&&w.tasks[1].status==VS_TASK_PLANNED);
    /* A material change still resets and requires renewed acceptance. */
    CHECK(vs_workflow_set_plan(&w,"Changed plan",t,3)==0);
    CHECK(!vs_workflow_authorized(&w)&&w.phase==VS_WORKFLOW_AWAITING_ACCEPT);
    CHECK(w.tasks[0].status==VS_TASK_PLANNED);
    CHECK(vs_workflow_accept(&w)==0&&vs_workflow_authorized(&w));
    w.mode=VS_MODE_MANUAL;w.phase=VS_WORKFLOW_AWAITING_ACTION;
    CHECK(vs_workflow_approve_action(&w)==0&&vs_workflow_authorized(&w));
    CHECK(vs_workflow_consume_action_approval(&w)==0&&!w.action_approved&&w.pending_request[0]==0);
    vs_workflow_reject(&w);
    CHECK(!vs_workflow_authorized(&w)&&w.phase==VS_WORKFLOW_PLANNING);
    t[2].dependencies[0]=3;
    CHECK(vs_workflow_set_plan(&w,"Cycle",t,3)!=0);
    t[0].dependency_count=1;t[0].dependencies[0]=2;
    t[1].dependency_count=1;t[1].dependencies[0]=3;
    t[2].dependency_count=1;t[2].dependencies[0]=1;
    CHECK(vs_workflow_set_plan(&w,"Long dependency cycle",t,3)!=0);
    t[0].dependency_count=0;t[1].dependency_count=0;t[2].dependency_count=0;t[1].parent_id=3;t[2].parent_id=2;
    CHECK(vs_workflow_set_plan(&w,"Parent cycle",t,3)!=0);
    puts("workflow tests passed");
    return 0;
}
