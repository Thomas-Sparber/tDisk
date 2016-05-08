import	{NewDisk}				from	'./newdisk';
import	{Component}				from	'angular2/core';
import	{DiskService}			from	'./disk.service';
import	{DisksComponent}		from	'./disks.component';
import	{DummyComponent}		from	'./dummy.component';
import	{FileshareService}		from	'./fileshare.service';
import	{FileshareComponent}	from	'./fileshare.component';
import	{DiskDetailComponent}	from	'./disk-detail.component';
import	{RouteConfig, ROUTER_DIRECTIVES, ROUTER_PROVIDERS} from 'angular2/router';


@Component({
	selector: 'my-app',
	templateUrl: 'app/app.component.html',
	styleUrls: ['app/app.component.css'],
	directives:	[ROUTER_DIRECTIVES],
	providers:	[
		DiskService, //providers array tells Angular to create a fresh instance of the Service when it creates a new AppComponent
		FileshareService,
		ROUTER_PROVIDERS
	]	
})

@RouteConfig([
	{
		path: '/disks',
		name: 'Disks',
		component: DisksComponent,
		useAsDefault: true
	},
	{
		path: '/fileshare',
		name: 'Fileshare',
		component: FileshareComponent
	},
	
	{
        path: '/detail/:minornumber',			//colon (:) in path indicates that :id is a placeholder (filled with a specific disk id when navigating to DiskDetailComponent.
		name: 'DiskDetail',
		component: DiskDetailComponent
	},
	
		{
		path: '/newdisk',
		name: 'NewDisk',
		component: NewDisk
	}
	
	
])


export class AppComponent {
	title = 'tDisk memory booster [BETA]';
	

}