import { Component } from 'angular2/core';
import { RouteConfig, ROUTER_DIRECTIVES, ROUTER_PROVIDERS } from 'angular2/router';
import { HeroesComponent } from './heroes.component';
import { HeroService } from './hero.service';
import { DashboardComponent } from './dashboard.component';
import { HeroDetailComponent } from './hero-detail.component';

@Component({
    selector: 'my-app',
    template: `
        <h1>{{title}}</h1>
        <nav>
            <a [routerLink]="['Dashboard']">Dashboard</a>
            <a [routerLink]="['Heroes']">Heroes</a>  <!-- anchor tag -> clicked -> triggers navigation || ['abc'] = link parameters array, quoted name of route 2follow -->
        </nav>
        <router-outlet></router-outlet>         <!-- where 2display? -->
    `,
    directives: [ROUTER_DIRECTIVES],
    providers: [                        // Services importieren
        ROUTER_PROVIDERS,  
        HeroService
    ],
    styleUrls: ['app/app.component.css']
})

@RouteConfig([      //array of route definitions      
    {
        path: '/heroes',
        name: 'Heroes',
        component: HeroesComponent
    },
        
    {
        path: '/dashboard',
        name: 'Dashboard',
        component: DashboardComponent,
        useAsDefault: true
    },

    {
        path: '/detail/:id',
        name: 'HeroDetail',
        component: HeroDetailComponent
    }
                
])


export class AppComponent {
    title = 'Tour of Heroes'
}


